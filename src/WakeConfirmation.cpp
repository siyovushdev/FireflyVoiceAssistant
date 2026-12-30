#include "firefly/voice/WakeConfirmation.h"
#include "Text.h"
#include <chrono>
#include <cmath>
#include <exception>
#include <stdexcept>
namespace firefly::voice {
namespace {
enum class Name { Missing, Invocation, Mention };
Name classify(std::string_view text) {
    if (text.size() > 1024) return Name::Missing;
    const auto words = detail::words(text);
    for (std::size_t i = 0; i < words.size(); ++i) {
        // Keep the accepted STT alias Afina. A later name is not an invocation:
        // retrying a cropped tail could turn "её зовут Амина" into "Амина".
        if (words[i] == "амина" || words[i] == "афина")
            return i == 0 ? Name::Invocation : Name::Mention;
    }
    return Name::Missing;
}
}
bool SttWakeConfirmation::matches(std::string_view text) {
    return classify(text) == Name::Invocation;
}
WakeConfirmationResult SttWakeConfirmation::confirm(const std::vector<float>& pcm) {
    const auto start = std::chrono::steady_clock::now();
    WakeConfirmationResult result;
    try {
        if (pcm.empty() || pcm.size() > 3 * SampleRate + 8 * FrameSamples) throw std::invalid_argument("Invalid wake history");
        for (float sample : pcm)
            if (!std::isfinite(sample) || sample < -1 || sample > 1) throw std::invalid_argument("Invalid wake PCM");
        // One full context, then one bounded tail if context obscures the name.
        // No gain, VAD, normalization, padding, model reload or transcript repair.
        result.attempts.push_back(recognizer_.recognize(pcm));
        if (!result.attempts.back().success) {
            result.reason = "stt_unavailable";
        } else {
            const auto name = classify(result.attempts.back().text);
            result.accepted = name == Name::Invocation;
            constexpr std::size_t TailSamples = SampleRate * 1600 / 1000;
            if (name == Name::Missing && pcm.size() > TailSamples) {
                result.attempts.push_back(recognizer_.recognize({pcm.end() - TailSamples, pcm.end()}));
                if (!result.attempts.back().success) result.reason = "stt_unavailable";
                else result.accepted = matches(result.attempts.back().text);
            }
            if (name == Name::Mention) result.reason = "name_mentioned";
            if (result.reason.empty()) result.reason = result.accepted ? "name_confirmed" : "name_not_found";
        }
    } catch (const std::exception&) { result.accepted = false; result.reason = "confirmation_failed"; }
    result.processingMs = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - start).count();
    return result;
}
}
