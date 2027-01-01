// Included in the AUAudioUnit implementation. No Objective-C messaging or
// allocation in the render block. Only the single negotiated bus is accepted.
- (BOOL)shouldBypassEffect { return mEffectBypassed.load (std::memory_order_relaxed); }
- (void)setShouldBypassEffect:(BOOL)bypass { mEffectBypassed.store (bypass, std::memory_order_relaxed); }

- (AUInternalRenderBlock)internalRenderBlock
{
    auto* plug = mPlug;
    auto* input = mBufferedInputBuses.Get (0);
    auto* output = mBufferedOutputBuses.Get (0);
    auto* bypassed = &mEffectBypassed;
    AUHostMusicalContextBlock context = self.musicalContextBlock;

    return ^AUAudioUnitStatus (AudioUnitRenderActionFlags* flags, const AudioTimeStamp* timestamp,
                               AVAudioFrameCount frames, NSInteger bus, AudioBufferList* destination,
                               const AURenderEvent* events, AURenderPullInputBlock pull) {
        if (bus != 0) return kAudioUnitErr_InvalidElement;
        if (!timestamp || !destination) return kAudio_ParamError;
        if (!input->originalAudioBufferList || !output->originalAudioBufferList) return kAudioUnitErr_Uninitialized;
        if (frames > input->maxFrames || frames > output->maxFrames) return kAudioUnitErr_TooManyFramesToProcess;
        if (!pull) return kAudioUnitErr_NoConnection;

        const auto bytes = static_cast<UInt32> (frames * sizeof (float));
        if (destination->mNumberBuffers != output->originalAudioBufferList->mNumberBuffers)
            return kAudioUnitErr_FormatNotSupported;
        for (UInt32 i = 0; i < destination->mNumberBuffers; ++i)
        {
            const auto& buffer = destination->mBuffers[i];
            if (buffer.mData && buffer.mDataByteSize < bytes) return kAudio_ParamError;
        }

        // Upstream can replace every mData pointer with its own. Keep those
        // pointers out of the owned PCM buffer and discard them after use.
        struct { UInt32 count; AudioBuffer buffers[2]; } source {};
        auto* sourceList = reinterpret_cast<AudioBufferList*> (&source);
        const auto* owned = input->originalAudioBufferList;
        if (owned->mNumberBuffers > 2) return kAudioUnitErr_FormatNotSupported;
        source.count = owned->mNumberBuffers;
        for (UInt32 i = 0; i < owned->mNumberBuffers; ++i)
            source.buffers[i] = { 1, bytes, owned->mBuffers[i].mData };

        AudioUnitRenderActionFlags inputFlags = 0;
        const auto status = pull (&inputFlags, timestamp, frames, 0, sourceList);
        if (status != noErr) return status;
        if (source.count != owned->mNumberBuffers) return kAudioUnitErr_FormatNotSupported;
        for (UInt32 i = 0; i < owned->mNumberBuffers; ++i)
        {
            auto& buffer = source.buffers[i];
            if (inputFlags & kAudioUnitRenderAction_OutputIsSilence)
            {
                buffer = { 1, bytes, owned->mBuffers[i].mData };
                std::memset (buffer.mData, 0, bytes);
            }
            if (!buffer.mData || buffer.mNumberChannels != 1 || buffer.mDataByteSize < bytes)
                return kAudio_ParamError;
            buffer.mDataByteSize = bytes;
        }
        plug->AttachInputBuffers (sourceList);
        output->prepareOutputBufferList (destination, frames, false);
        plug->AttachOutputBuffers (destination, 0);

        // A missing context or a failed tempo query must not reset synced taps.
        ITimeInfo info;
        info.mTempo = plug->GetTempo();
        double tempo = 0.;
        if (context && context (&tempo, nullptr, nullptr, nullptr, nullptr, nullptr)
            && std::isfinite (tempo) && tempo > 0.) info.mTempo = tempo;

        // A silent input can still have an audible delay or reverb tail.
        if (flags) *flags &= ~kAudioUnitRenderAction_OutputIsSilence;
        plug->ProcessWithEvents (timestamp, frames, events, info);
        if (bypassed->load (std::memory_order_relaxed)) plug->OutputDry (frames);
        return noErr;
    };
}
