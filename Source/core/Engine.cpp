#include "Engine.h"
#include <algorithm>
#include <cmath>

namespace sillage
{

Engine::Engine()
{
    pendingEvents.reserve (512);
    audioEvents.reserve (512);
    worker = std::thread ([this] { workerLoop(); });
}

Engine::~Engine()
{
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        stopping = true;
    }
    wake.notify_all();
    if (worker.joinable())
        worker.join();
}

void Engine::prepare (double newSampleRate)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    for (auto& v : voices)
        v.prepare (sampleRate);
}

//==============================================================================
void Engine::setSource (SourcePtr newSource, bool keepSelection)
{
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        source = std::move (newSource);
    }
    requestJob (true, keepSelection);
}

void Engine::setAnalysisSettings (const AnalysisSettings& s)
{
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        analysisSettings = s;
    }
    requestJob (true, false);
}

void Engine::setRenderSettings (const RenderSettings& s)
{
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        renderSettings = s;
    }
    requestJob (false, false);
}

void Engine::setSelection (uint64_t mask)
{
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        selection = mask;
    }
    requestJob (false, false);
}

void Engine::reanalyse() { requestJob (true, false); }

SourcePtr Engine::getSource() const     { const std::lock_guard<std::mutex> l (stateLock); return source; }
AnalysisPtr Engine::getAnalysis() const { const std::lock_guard<std::mutex> l (stateLock); return analysis; }
uint64_t Engine::getSelection() const   { const std::lock_guard<std::mutex> l (stateLock); return selection; }
std::string Engine::getStatus() const   { const std::lock_guard<std::mutex> l (stateLock); return status; }
bool Engine::isBusy() const             { return busy.load(); }

TailPtr Engine::getTail() const
{
    const std::lock_guard<std::mutex> lock (tailLock);
    return currentTail;
}

double Engine::getRootNote() const
{
    return autoRoot.load() ? detectedRoot.load() : (double) manualRoot.load();
}

void Engine::collectGarbage()
{
    const auto current = getTail();
    const std::lock_guard<std::mutex> lock (stateLock);
    // use_count() == 1: only keepAlive still holds it, so no voice can reach it any more.
    keepAlive.erase (std::remove_if (keepAlive.begin(), keepAlive.end(),
                                     [&] (const TailPtr& t) { return t != current && t.use_count() == 1; }),
                     keepAlive.end());
}

//==============================================================================
void Engine::requestJob (bool analyse, bool keepSelection)
{
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        if (source == nullptr)
            return;
        if (analyse)
        {
            analyseRequested = true;
            keepSelectionRequested = keepSelection;
        }
        renderRequested = true;
        busy = true;
    }
    wake.notify_all();
}

void Engine::workerLoop()
{
    for (;;)
    {
        SourcePtr src;
        AnalysisPtr previous;
        AnalysisSettings aSettings;
        RenderSettings rSettings;
        uint64_t mask = 0;
        bool analyse = false, keepSelection = false;

        {
            std::unique_lock<std::mutex> lock (stateLock);
            wake.wait (lock, [this] { return stopping || renderRequested; });
            if (stopping)
                return;

            src = source;
            previous = analysis;
            aSettings = analysisSettings;
            rSettings = renderSettings;
            mask = selection;
            analyse = analyseRequested || analysis == nullptr;
            keepSelection = keepSelectionRequested;
            analyseRequested = renderRequested = keepSelectionRequested = false;
            status = analyse ? "Analysing..." : "Rendering...";
        }

        if (src == nullptr)
        {
            busy = false;
            continue;
        }

        auto an = analyse ? analyseTail (*src, aSettings) : previous;
        if (analyse && ! keepSelection)
            mask = allPartialsMask ((int) an->partials.size());
        auto tail = an->ok ? renderTail (*src, *an, mask, rSettings) : nullptr;

        {
            const std::lock_guard<std::mutex> lock (stateLock);
            analysis = an;
            selection = mask;
            status = an->message;
            if (tail != nullptr)
                keepAlive.push_back (tail);
            if (an->fundamental > 0.0)
                detectedRoot = frequencyToMidi (an->fundamental);
            busy = renderRequested; // another request may already be waiting
        }
        {
            const std::lock_guard<std::mutex> lock (tailLock);
            currentTail = tail;
        }

        if (onChange)
            onChange();
    }
}

//==============================================================================
void Engine::noteOn (int note, float velocity)
{
    const std::lock_guard<std::mutex> lock (eventLock);
    if (pendingEvents.size() < pendingEvents.capacity())
        pendingEvents.push_back ({ velocity > 0.0f ? Event::on : Event::off, note, velocity });
}

void Engine::noteOff (int note)
{
    const std::lock_guard<std::mutex> lock (eventLock);
    if (pendingEvents.size() < pendingEvents.capacity())
        pendingEvents.push_back ({ Event::off, note, 0.0f });
}

void Engine::allNotesOff()
{
    const std::lock_guard<std::mutex> lock (eventLock);
    if (pendingEvents.size() < pendingEvents.capacity())
        pendingEvents.push_back ({ Event::allOff, 0, 0.0f });
}

void Engine::pitchBend (double semitones)
{
    const std::lock_guard<std::mutex> lock (eventLock);
    if (pendingEvents.size() < pendingEvents.capacity())
        pendingEvents.push_back ({ Event::bend, 0, (float) semitones });
}

VoiceParams Engine::currentParams() const
{
    VoiceParams p;
    p.mix      = mix.load();
    p.contrast = contrast.load();
    p.width    = width.load();
    p.attack   = attack.load();
    p.release  = release.load();
    p.gainDb   = gainDb.load();
    return p;
}

void Engine::handle (const Event& e)
{
    const auto params = currentParams();
    switch (e.type)
    {
        case Event::on:
        {
            if (audioTail == nullptr)
                return;
            for (auto& v : voices) // retrigger: release the same note first
                if (v.isActive() && ! v.isReleasing() && v.getNote() == e.note)
                    v.release (params);

            Voice* chosen = nullptr;
            for (auto& v : voices)
                if (! v.isActive()) { chosen = &v; break; }
            if (chosen == nullptr) // steal: oldest releasing voice, else oldest voice
                for (int pass = 0; pass < 2 && chosen == nullptr; ++pass)
                    for (auto& v : voices)
                        if ((pass == 1 || v.isReleasing()) && (chosen == nullptr || v.startOrder < chosen->startOrder))
                            chosen = &v;

            chosen->start (audioTail, e.note, getRootNote(), std::clamp (e.value, 0.0f, 1.0f), params);
            chosen->setBend (bendSemitones);
            chosen->startOrder = ++noteCounter;
            break;
        }
        case Event::off:
            for (auto& v : voices)
                if (v.isActive() && ! v.isReleasing() && v.getNote() == e.note)
                    v.release (params);
            break;
        case Event::allOff:
            for (auto& v : voices)
                v.release (params);
            break;
        case Event::bend:
            bendSemitones = e.value;
            for (auto& v : voices)
                if (v.isActive()) v.setBend (bendSemitones);
            break;
    }
}

void Engine::process (float* left, float* right, int numSamples)
{
    std::fill (left, left + numSamples, 0.0f);
    if (right != nullptr)
        std::fill (right, right + numSamples, 0.0f);

    if (tailLock.try_lock())
    {
        audioTail = currentTail;
        tailLock.unlock();
    }

    if (eventLock.try_lock())
    {
        std::swap (pendingEvents, audioEvents);
        eventLock.unlock();
        for (const auto& e : audioEvents)
            handle (e);
        audioEvents.clear();
    }

    const auto params = currentParams();
    for (auto& v : voices)
        v.render (left, right, numSamples, params);
}

} // namespace sillage
