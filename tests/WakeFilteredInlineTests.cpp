// Production orchestration/VoiceProcessor/CommandEngine/SafetyGate; only audio,
// KWS, VAD and recognition are deterministic doubles (no actuator or model).
#include "TestSupport.h"
#include "firefly/voice/WakeVoiceLoop.h"
#include "firefly/llm/CompactActionDecoder.h"
#include <algorithm>
#include <atomic>
#include <iostream>
#include <thread>
using namespace firefly;
using namespace firefly::voice;
namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct Vad:SpeechDetector {
    int64_t received=0,start=-1,end=0;
    int silenceFrames=1;
    Detection accept(const float* p,int n)override {
        const auto previous=received;received+=n;
        const auto first=std::find_if(p,p+n,[](float v){return v>0;});
        if(first!=p+n){if(start<0)start=previous+(first-p);auto last=p+n;while(last>first&&last[-1]==0)--last;end=previous+(last-p);return {true,{}};}
        if(start>=0 && received-end<silenceFrames*FrameSamples)return {true,{}};
        if(start>=0){auto b=start;start=-1;return {false,{{b,end}}};}return {};
    }
    void reset()override{received=end=0;start=-1;}
};
struct Source:AudioSource {
    std::function<void(float*,int)> next;
    int read(float* p,int n)override{next(p,n);std::this_thread::sleep_for(std::chrono::microseconds(100));return n;}
};
struct Wake:WakeDetector {
    int calls=0,trigger=40;bool second=false;
    bool accept(const float*,int)override{return ++calls==trigger || (second && calls==200);}
    void reset()override{}
};
struct Ack:WakeAcknowledgement {
    int starts=0;
    void start()override{++starts;}
    AcknowledgementStatus poll()override{return AcknowledgementStatus::Complete;}
    void cancel()noexcept override{}
};
struct Rec:SpeechRecognizer {
    std::string text;
    RecognitionResult recognize(const std::vector<float>&)override{return {true,text,{},0};}
};
struct Model:LlmEngine {std::string infer(std::string_view)override{return "[40]";}};
void scenario(const std::string& kind,const std::string& text="амина включи свет на кухне",bool allowed=true) {
    Source source;Wake wake;Ack ack;Vad vad;VoiceSegmenter segmenter(vad,{0,0,15000});
    Rec rec;rec.text=text;Model model;const auto& f=test::fixture();
    CommandEngine engine(model,f.parser,f.domain,[&](std::string_view raw){return llm::CompactActionDecoder(f.domain,{"device_kitchen_light","action_set_brightness"}).decode(raw);});
    VoiceProcessor processor(rec,engine);
    std::atomic<int> reads{0};std::atomic<bool> entered{false},finished{false};
    std::atomic<bool> stop{false};int processed=0,emitted=0,waits=0,rejected=0;std::string phase;int afterBeepFrames=0;
    auto time=std::chrono::steady_clock::time_point{};
    WakeInputPolicy policy{false,7};
    wake.second=kind=="switch";const bool wrapped=kind=="wrapped";const int shift=wrapped?100:0;wake.trigger+=shift;
    const int commandStart=(kind=="late"?53:42)+shift,commandEnd=60+shift;
    source.next=[&](float* p,int n){
        const int frame=++reads;check(frame<1500,"Filtered inline stalled");time+=std::chrono::milliseconds(32);
        if(kind=="switch" && entered && frame>=50)policy={true,8};
        float value=0;
        if(frame>=30+shift && frame<=40+shift)value=.3f;
        if(frame>=commandStart && frame<=commandEnd)value=.6f;
        if(kind=="switch" && (phase=="LISTENING_COMMAND" || phase=="CAPTURING_COMMAND"))value=++afterBeepFrames<=10?.6f:0;
        std::fill(p,p+n,value);
        if((kind=="reject" || kind=="error" || kind=="timeout") && rejected)stop=true;
        
        if(kind=="stop" && entered)stop=true;
        if(kind=="name" && phase=="LISTENING_COMMAND")stop=true;
    };
    runWakeVoiceLoop(source,wake,segmenter,{},[&](const Utterance& u){
        ++processed;check(finished,"Command ran concurrently with wake STT");
        check(u.wakeAdmitted,"Lost admission");
        if(kind=="switch"){check(!u.inlineWake && u.inputGeneration==8 && ack.starts==1 && u.audio==std::vector<float>(10*FrameSamples,.6f),"New mode did not use fresh post-beep PCM");rec.text="включи свет на кухне";}
        else check(u.inlineWake && u.inputGeneration==7,"Lost inline generation");
        if(kind!="name" && kind!="switch"){
            std::vector<float> expected(11*FrameSamples,.3f);
            expected.insert(expected.end(),(commandStart-(41+shift))*FrameSamples,0);
            expected.insert(expected.end(),(commandEnd-commandStart+1)*FrameSamples,.6f);
            if(u.audio!=expected)throw std::runtime_error(kind+": lost/duplicated PCM; actual="+std::to_string(u.audio.size())+" expected="+std::to_string(expected.size()));
        }
        return processor.process(u);
    },[&](const VoiceResult& r){
        ++emitted;
        if(kind=="name"){check(r.wakeOnly,"Wake alone did not re-beep");return;}
        check(allowed ? std::holds_alternative<actions::GenericAction>(r.action) : std::holds_alternative<actions::Unsupported>(r.action),"Safety result wrong for original transcript");
        stop=true;
    },[&](const std::string& p){phase=p;if(p=="WAITING_WAKE")++waits;if(p=="WAKE_REJECTED")++rejected;},[&]{return stop.load();},[&]{return time;},&ack,[&](const std::vector<float>& pcm){
        entered=true;check(pcm.size()>=8*FrameSamples,"Missing wake tail");
        while(reads<67+shift && !stop)std::this_thread::yield();
        if(kind=="timeout")while(reads<110+shift)std::this_thread::yield();
        finished=true;if(kind=="error")throw std::runtime_error("STT error");return kind!="reject";
    },[&]{return policy;});
    check(finished,"Verifier not joined");
    if(kind=="stop" || kind=="reject" || kind=="error" || kind=="timeout")
        check(processed==0 && emitted==0 && ack.starts==0,"Unadmitted/cancelled audio executed or beeped");
    else check(processed==1 && emitted==1 && ack.starts==((kind=="name" || kind=="switch")?1:0),"Inline not exactly once or wrong beep");
}
void earlyProposal(const std::string& kind) {
    const bool inlineWake = kind == "inline";
    Source source;
    Wake wake;
    Ack ack;
    Vad normal, fast;
    normal.silenceFrames = 16;
    fast.silenceFrames = 2;
    VoiceSegmenter finalVad(normal), earlyVad(fast, {300, 64, 15000});
    WakeInputPolicy policy{!inlineWake, 9};
    WakeConfig config;
    if (kind == "timeout") config.commandTimeout = std::chrono::milliseconds(1000);
    auto time = std::chrono::steady_clock::time_point{};
    std::atomic<int> reads{0};
    std::atomic<bool> confirmed{false}, pending{false};
    int armed = 0, afterBeep = 0, proposals = 0, cancelled = 0, processed = 0, bufferedAt = 0;
    bool stop = false, failed = false;
    std::string phase;
    source.next = [&](float* pcm, int n) {
        const int frame = ++reads;
        check(frame < 700, "Early proposal test stalled");
        time += std::chrono::milliseconds(32);
        if (pending && kind == "error") throw std::runtime_error("capture interrupted");
        float value = frame >= 30 && frame <= 40 ? .3f : 0.f;
        // Split the name from the command and let confirmation buffer both.
        if (inlineWake && frame >= 45 && frame <= 59) value = .6f;
        if (phase == "LISTENING_COMMAND" || phase == "CAPTURING_COMMAND") {
            ++afterBeep;
            // A 256 ms hesitation must not execute the first part.
            if (afterBeep <= 10) value = .6f;
            if (afterBeep >= 19 && afterBeep <= 26) value = .4f;
        }
        std::fill(pcm, pcm + n, value);
    };
    try {
        runWakeVoiceLoop(source, wake, finalVad, config, [&](const Utterance& u) {
            ++processed;
            check(pending && u.inlineWake == inlineWake && u.inputGeneration == 9, "Wrong proposal session");
            if (!inlineWake)
                check(std::count(u.audio.begin(), u.audio.end(), .4f) == 8 * FrameSamples, "Executed a partial phrase");
            return VoiceResult{};
        }, [&](const VoiceResult&) {
            check(!pending, "Proposal survived command completion");
            stop = true;
        }, [&](const std::string& state) {
            phase = state;
            if (state == "CAPTURING_INLINE_COMMAND") bufferedAt = reads;
            if (state == "WAITING_WAKE" && ++armed == 2) {
                check(!pending, "Proposal survived rearm");
                stop = true;
            }
        }, [&] { return stop; }, [&] { return time; }, &ack, [&](const std::vector<float>&) {
            if (inlineWake) while (reads < 64) std::this_thread::yield();
            confirmed = true;
            return true;
        }, [&] { return policy; }, &earlyVad, [&](std::optional<Utterance> u) {
            if (!u) {
                check(pending, "Unpaired proposal cancellation");
                pending = false;
                ++cancelled;
                return;
            }
            check(confirmed && !pending && u->wakeAdmitted && u->inputGeneration == 9 &&
                  u->inlineWake == inlineWake, "Early recognition bypassed wake verification");
            check(std::count(u->audio.begin(), u->audio.end(), .6f) == (inlineWake ? 15 : 10) * FrameSamples,
                  "Early proposal contained only the wake word or lost command audio");
            check(std::count(u->audio.begin(), u->audio.end(), .3f) == (inlineWake ? 11 : 0) * FrameSamples,
                  "Incorrect wake prefix for capture mode");
            if (inlineWake) check(reads == bufferedAt, "Buffered command missed early detection");
            pending = true;
            ++proposals;
            if (kind == "stop") stop = true;
            if (kind == "switch") ++policy.generation;
            if (kind == "timeout") time += std::chrono::seconds(2);
        });
    } catch (const std::runtime_error& e) {
        if (std::string(e.what()) != "capture interrupted") throw;
        failed = true;
    }
    check(!pending && proposals == 1 && cancelled == 1, "Proposal did not retire exactly once");
    check(failed == (kind == "error"), "Capture failure not exercised");
    check(processed == ((inlineWake || kind == "pause") ? 1 : 0), "Tentative speech reached dispatch");
}
void segmentHistory(){
    Vad vad;VoiceSegmenter segmenter(vad,{0,0,1000});
    Utterance bad{{10,100},std::vector<float>(90),{}};
    check(!segmenter.includeEarlierSpeech(bad,0).error.empty(),"Unavailable history accepted");
}
}
int main(){try{
    for (const auto* kind : {"inline", "pause", "stop", "switch", "timeout", "error"}) earlyProposal(kind);
    segmentHistory();for(const auto* kind:{"immediate","late","wrapped","switch","stop","reject","error","timeout"})scenario(kind);
    scenario("name","амина");
    for(const auto* text:{"амина не включай свет на кухне","амина да я включил свет на кухне","амина да горит свет на кухне","включи свет на кухне"})scenario("late",text,false);
    scenario("late","афина выключи свет на кухне");
    std::cout<<"Filtered inline: exact buffered PCM/gap, delayed STT, ring wrap, cancellation, deadlines, wake-only beep, malicious-model safety and positive controls passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
