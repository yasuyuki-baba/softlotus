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
    if (!unit) return @"";
    const auto* text = unit->mPlug->GetParamDisplay (param.address, value ? *value : param.value);
    return [NSString stringWithUTF8String:text];
  };
  mParameterTree.implementorValueFromStringCallback = ^(AUParameter* param, NSString* string) {
    IPLUG_AUAUDIOUNIT* unit = weakUnit;
    return unit ? unit->mPlug->GetParamStringToValue (param.address, string.UTF8String) : 0.f;
  };
