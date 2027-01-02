// Included in the AUAudioUnit implementation. Synchronous recall keeps a
// subsequent state restore or parameter write ahead of any older selection.
- (AUAudioUnitPreset*)currentPreset
{
    const auto preset = mPlug->GetAUPreset();
    NSString* name = CFBridgingRelease (preset.presetName);
    if (preset.presetNumber >= 0 && preset.presetNumber < mPresets.count)
        return mPresets[preset.presetNumber];
    return name ? NewAUPreset (-1, name) : nil;
}

- (void)setCurrentPreset:(AUAudioUnitPreset*)preset
{
    if (!preset) return;
    if (preset.number < 0)
        mPlug->SetAUCustomPreset ((__bridge CFStringRef) preset.name);
    else if (preset.number < mPresets.count)
        mPlug->RestorePreset (static_cast<int> (preset.number));
}

- (NSDictionary<NSString*, id>*)fullState
{
    IByteChunk chunk;
    if (!mPlug->SerializeState (chunk)) return nil;
    AUAudioUnitPreset* preset = self.currentPreset;
    if (!preset.name) return nil;
    return @{
        @kAUPresetVersionKey: @(mPlug->GetPluginVersion (false)),
        @kAUPresetTypeKey: @(mPlug->GetAUPluginType()),
        @kAUPresetSubtypeKey: @(mPlug->GetUniqueID()),
        @kAUPresetManufacturerKey: @(mPlug->GetMfrID()),
        @kAUPresetNameKey: preset.name,
        @"SoftLotusCustomPreset": @(preset.number < 0),
        @kAUPresetDataKey: [NSData dataWithBytes:chunk.GetData() length:chunk.Size()]
    };
}

- (void)setFullState:(NSDictionary<NSString*, id>*)state
{
    // The desktop AU reader checks identity, types, size and the complete XML
    // payload before replacing either comparison side.
    if (mPlug->SetState ((__bridge CFPropertyListRef) state) == noErr)
        mPlug->DirtyParametersFromUI();
}
