#include "firefly/voice/WakeConfirmation.h"
#include "Text.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <exception>
#include <stdexcept>
namespace firefly::voice {
namespace {
constexpr std::size_t TailSamples = SampleRate * 1600 / 1000;
enum class Name { Missing, Invocation, Mention, SplitWithContinuation };
Name classify(std::string_view text) {
    if (text.size() > 1024) return Name::Missing;
    const auto words = detail::words(text);
    for (std::size_t i = 0; i < words.size(); ++i) {
        // Keep the accepted STT alias Afina. A later name is not an invocation:
        // retrying a cropped tail could turn "её зовут Амина" into "Амина".
        if (words[i] == "амина" || words[i] == "афина")
            return i == 0 ? Name::Invocation : Name::Mention;
    }
    if (words.size() > 2 && words[0] == "а" && words[1] == "мина")
        return Name::SplitWithContinuation;
    return Name::Missing;
}

// For a possible split name, find a pause between two speech bursts in the
// usual retry window. Keep all the leading context and 100 ms of the gap.
// With no clear separation, leave the original retry window intact.
std::size_t nameWindow(const float* tail) {
    constexpr std::size_t Block = SampleRate / 100; // 10 ms
    constexpr int Quiet = 10;
    std::array<double, TailSamples / Block> level{};
    for (std::size_t i = 0; i < TailSamples; ++i)
        level[i / Block] += std::abs(tail[i]);
    const double threshold = 0.04 * *std::max_element(level.begin(), level.end());
    const auto active = [threshold](double value) { return value > threshold; };
    const auto begin = std::find_if(level.begin(), level.end(), active);
    if (begin == level.end() || begin < level.begin() + Quiet) return TailSamples;

    auto end = begin + 1;
    for (auto it = end; it != level.end(); ++it) {
        if (!active(*it)) continue;
        if (it - end >= Quiet) {
            // Leave 100 ms of quiet on either side of the cut plus a
            // block for frame alignment. Never skip to a later pause.
            if (it - end <= 2 * Quiet || end - begin < 30 || end - begin > 80 ||
                std::count_if(it, level.end(), active) < 6) return TailSamples;
            return (end - level.begin() + Quiet) * Block;
        }
        end = it + 1;
    }
    return TailSamples;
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
        // One full context, then at most one retry on an original PCM slice.
        // No gain, VAD, normalization, padding, model reload or transcript repair.
        result.attempts.push_back(recognizer_.recognize(pcm));
        if (!result.attempts.back().success) {
            result.reason = "stt_unavailable";
        } else {
            const auto name = classify(result.attempts.back().text);
            result.accepted = name == Name::Invocation;
            if ((name == Name::Missing || name == Name::SplitWithContinuation) && pcm.size() > TailSamples) {
                const auto* tail = pcm.data() + pcm.size() - TailSamples;
                const auto length = name == Name::SplitWithContinuation ? nameWindow(tail) : TailSamples;
                result.attempts.push_back(recognizer_.recognize({tail, tail + length}));
                if (!result.attempts.back().success) result.reason = "stt_unavailable";
                else if (length < TailSamples) {
                    // A cropped retry must yield exactly the complete name.
                    const auto& text = result.attempts.back().text;
                    if (text.size() <= 1024) {
                        const auto words = detail::words(text);
                        result.accepted = words.size() == 1 && words.front() == "амина";
                    }
                } else result.accepted = matches(result.attempts.back().text);
            }
            if (name == Name::Mention) result.reason = "name_mentioned";
            if (result.reason.empty()) result.reason = result.accepted ? "name_confirmed" : "name_not_found";
        }
    } catch (const std::exception&) { result.accepted = false; result.reason = "confirmation_failed"; }
    result.processingMs = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - start).count();
    return result;
}
}
