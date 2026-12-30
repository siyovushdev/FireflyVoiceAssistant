#pragma once
#include "firefly/voice/WakeDetector.h"
#include <memory>
namespace firefly::voice {
// The optional second PCM stream is only for candidates subject to STT confirmation.
// Both workers use the same pinned model and never own the microphone.
class AminaWakeDetector final : public WakeDetector {
public:
    AminaWakeDetector(const WakeConfig& config, const std::string& python, const std::string& worker,
                      bool sttConfirmation = false);
    ~AminaWakeDetector() override;
    bool accept(const float* samples, int count) override;
    void reset() override;
private:
    struct Impl;
    std::unique_ptr<Impl> primary_, slower_;
};
}
