  // The host can retain the parameter tree or close the AU while a timer
  // is pending. Keep the AU alive only for the duration of each callback.
  mPresets = pPresets;
  mEffectBypassed.store (false);
  __weak IPLUG_AUAUDIOUNIT* weakUnit = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    NSTimer* timer = [NSTimer timerWithTimeInterval:IDLE_TIMER_RATE / 1000. repeats:YES block:^(NSTimer* sender) {
      __attribute__((objc_precise_lifetime)) IPLUG_AUAUDIOUNIT* unit = weakUnit;
      if (unit) unit->mPlug->RunIdleTimer();
      else [sender invalidate];
    }];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
  });
  mParameterTree.implementorValueObserver = ^(AUParameter* param, AUValue value) {
    IPLUG_AUAUDIOUNIT* unit = weakUnit;
    if (unit) unit->mPlug->SetParameterFromValueObserver (param.address, value);
  };
  mParameterTree.implementorValueProvider = ^(AUParameter* param) {
    IPLUG_AUAUDIOUNIT* unit = weakUnit;
    return unit ? unit->mPlug->GetParameter (param.address) : 0.f;
  };
  mParameterTree.implementorStringFromValueCallback = ^NSString* (AUParameter* param, const AUValue* value) {
    IPLUG_AUAUDIOUNIT* unit = weakUnit;
    if (!unit || param.address >= static_cast<AUParameterAddress> (unit->mPlug->NParams())) return @"";
    // A host can request multiple strings concurrently. Keep the formatted
    // value alive in this callback until NSString has made its own copy.
    WDL_String text;
    unit->mPlug->GetParam (int (param.address))->GetDisplay (value ? *value : param.value, false, text);
    return [NSString stringWithUTF8String:text.Get()];
  };
  mParameterTree.implementorValueFromStringCallback = ^(AUParameter* param, NSString* string) {
    IPLUG_AUAUDIOUNIT* unit = weakUnit;
    if (!unit || param.address >= static_cast<AUParameterAddress> (unit->mPlug->NParams())) return 0.f;
    return static_cast<AUValue> (unit->mPlug->GetParam (int (param.address))->StringToValue (string.UTF8String));
  };
