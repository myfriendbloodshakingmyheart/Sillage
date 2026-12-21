#pragma once

#include "SillageCore.h"
#include "Voice.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace sillage
{

// Complete polyphonic Sillage instrument without any framework, used by the
// Max external. Analysis and rendering run on a background thread; notes can
// be sent from any thread; process() is real-time safe.
class Engine
{
public:
    Engine();
    ~Engine();

    void prepare (double sampleRate);

    //== Control (main thread) ===================================================
    void setSource (SourcePtr source, bool keepSelection = false);
    void setAnalysisSettings (const AnalysisSettings&);
    void setRenderSettings (const RenderSettings&);
    void setSelection (uint64_t mask);
    void reanalyse();

    SourcePtr   getSource() const;
    AnalysisPtr getAnalysis() const;
    TailPtr     getTail() const;
    uint64_t    getSelection() const;
    std::string getStatus() const;
    bool        isBusy() const;

    double getDetectedRootNote() const { return detectedRoot.load(); }
    double getRootNote() const;

    // Frees rendered tails no voice uses any more. Call regularly from a non-audio thread.
    void collectGarbage();

    // Called from the worker thread after each analysis or render.
    std::function<void()> onChange;

    //== Real-time parameters (any thread) =======================================
    std::atomic<float> mix { 0.0f }, contrast { 1.0f }, width { 0.6f };
    std::atomic<float> attack { 0.05f }, release { 1.5f }, gainDb { 0.0f };
    std::atomic<bool>  autoRoot { true };
    std::atomic<float> manualRoot { 60.0f };

    //== Notes (any thread, applied at the next audio block) =====================
    void noteOn (int note, float velocity);
    void noteOff (int note);
    void allNotesOff();
    void pitchBend (double semitones);

    //== Audio thread ============================================================
    // Writes (not adds) numSamples into left and right. right may be null (mono).
    void process (float* left, float* right, int numSamples);

    static constexpr int numVoices = 16;

private:
    struct Event { enum Type { on, off, allOff, bend } type; int note; float value; };

    void requestJob (bool analyse, bool keepSelection);
    void workerLoop();
    void handle (const Event&);
    VoiceParams currentParams() const;

    // State shared with the worker, protected by stateLock
    mutable std::mutex stateLock;
    SourcePtr source;
    AnalysisPtr analysis;
    AnalysisSettings analysisSettings;
    RenderSettings renderSettings;
    uint64_t selection = ~uint64_t (0);
    std::string status = "Send set <buffer~ name> to load a sound";
    std::vector<TailPtr> keepAlive;
    std::atomic<double> detectedRoot { 60.0 };

    // Worker
    std::thread worker;
    std::condition_variable wake;
    bool analyseRequested = false, renderRequested = false, keepSelectionRequested = false, stopping = false;
    std::atomic<bool> busy { false };

    // Tail currently offered to new notes
    mutable std::mutex tailLock;
    TailPtr currentTail;

    // Events from any thread to the audio thread
    std::mutex eventLock;
    std::vector<Event> pendingEvents, audioEvents;

    // Audio thread only
    TailPtr audioTail;
    std::array<Voice, numVoices> voices;
    uint64_t noteCounter = 0;
    double bendSemitones = 0.0;
    double sampleRate = 44100.0;
};

} // namespace sillage
