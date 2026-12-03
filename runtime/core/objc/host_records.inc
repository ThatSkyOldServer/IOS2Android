#define HOST_RECORD(name,type,method) {name,type,(Method)method}
static struct MethodRecord host_array_methods[]={
    HOST_RECORD("count","Q@:",array_count), HOST_RECORD("objectAtIndex:","@@:Q",array_at),
    HOST_RECORD("objectAtIndexedSubscript:","@@:Q",array_at),
    HOST_RECORD("firstObject","@@:",array_first), HOST_RECORD("lastObject","@@:",array_last),
    HOST_RECORD("copyWithZone:","@@:^v",sequence_copy), HOST_RECORD("mutableCopyWithZone:","@@:^v",sequence_copy),
    HOST_RECORD("containsObject:","B@:@",sequence_contains), HOST_RECORD("indexOfObject:","Q@:@",sequence_index),
    HOST_RECORD("countByEnumeratingWithState:objects:count:","Q@:^v^@Q",array_enumerate),
    HOST_RECORD("objectEnumerator","@@:",object_enumerator), HOST_RECORD("reverseObjectEnumerator","@@:",object_enumerator)
};
static struct MethodRecord host_mutable_array_methods[]={
    HOST_RECORD("addObject:","v@:@",sequence_add), HOST_RECORD("insertObject:atIndex:","v@:@Q",sequence_insert),
    HOST_RECORD("removeObjectAtIndex:","v@:Q",sequence_remove_at), HOST_RECORD("removeAllObjects","v@:",sequence_clear),
    HOST_RECORD("replaceObjectAtIndex:withObject:","v@:Q@",collection_replace)
};
static struct MethodRecord host_dictionary_methods[]={
    HOST_RECORD("count","Q@:",map_count), HOST_RECORD("objectForKey:","@@:@",map_get),
    HOST_RECORD("objectForKeyedSubscript:","@@:@",map_get), HOST_RECORD("allKeys","@@:",map_keys),
    HOST_RECORD("allValues","@@:",dictionary_values), HOST_RECORD("keyEnumerator","@@:",dictionary_enumerator),
    HOST_RECORD("objectEnumerator","@@:",dictionary_enumerator), HOST_RECORD("copyWithZone:","@@:^v",map_copy),
    HOST_RECORD("mutableCopyWithZone:","@@:^v",map_copy),
    HOST_RECORD("countByEnumeratingWithState:objects:count:","Q@:^v^@Q",map_enumerate)
};
static struct MethodRecord host_mutable_dictionary_methods[]={
    HOST_RECORD("setObject:forKey:","v@:@@",map_set), HOST_RECORD("removeObjectForKey:","v@:@",dictionary_remove),
    HOST_RECORD("removeAllObjects","v@:",dictionary_clear), HOST_RECORD("setObject:forKeyedSubscript:","v@:@@",dictionary_subscript)
};
static struct MethodRecord host_signature_methods[]={
    HOST_RECORD("numberOfArguments","Q@:",signature_property),HOST_RECORD("frameLength","Q@:",signature_property),
    HOST_RECORD("methodReturnLength","Q@:",signature_property),HOST_RECORD("methodReturnType","*@:",signature_return),
    HOST_RECORD("getArgumentTypeAtIndex:","*@:Q",signature_argument),HOST_RECORD("isOneway","B@:",signature_oneway)
};
static struct MethodRecord host_invocation_methods[]={
    HOST_RECORD("target","@@:",invocation_property),HOST_RECORD("selector",":@:",invocation_property),
    HOST_RECORD("methodSignature","@@:",invocation_property),HOST_RECORD("argumentsRetained","B@:",invocation_property),
    HOST_RECORD("setTarget:","v@:@",invocation_target),HOST_RECORD("setSelector:","v@::",invocation_selector),
    HOST_RECORD("setArgument:atIndex:","v@:^vq",invocation_set_argument),HOST_RECORD("getArgument:atIndex:","v@:^vq",invocation_get_argument),
    HOST_RECORD("setReturnValue:","v@:^v",invocation_set_return),HOST_RECORD("getReturnValue:","v@:^v",invocation_get_return),
    HOST_RECORD("retainArguments","v@:",invocation_retain_arguments),HOST_RECORD("invoke","v@:",invocation_invoke),
    HOST_RECORD("invokeWithTarget:","v@:@",invocation_invoke_target)
};
static struct MethodRecord host_advertising_methods[]={
    HOST_RECORD("advertisingIdentifier","@@:",advertising_id),
    HOST_RECORD("isAdvertisingTrackingEnabled","B@:",advertising_tracking_enabled)
};
static struct MethodRecord host_property_animator_methods[]={
    HOST_RECORD("initWithDuration:curve:animations:","@@:dq@?",property_animator_init),
    HOST_RECORD("addAnimations:","v@:@?",property_animator_add),HOST_RECORD("addCompletion:","v@:@?",property_animator_add),
    HOST_RECORD("startAnimation","v@:",property_animator_start),HOST_RECORD("startAnimationAfterDelay:","v@:d",property_animator_start_delay),
    HOST_RECORD("pauseAnimation","v@:",property_animator_pause),HOST_RECORD("stopAnimation:","v@:B",property_animator_stop),
    HOST_RECORD("finishAnimationAtPosition:","v@:q",property_animator_finish),HOST_RECORD("continueAnimationWithTimingParameters:durationFactor:","v@:@d",property_animator_continue),
    HOST_RECORD("duration","d@:",property_animator_metric),HOST_RECORD("fractionComplete","d@:",property_animator_metric),HOST_RECORD("setFractionComplete:","v@:d",property_animator_fraction),
    HOST_RECORD("state","q@:",property_animator_property),HOST_RECORD("isRunning","B@:",property_animator_property),HOST_RECORD("isReversed","B@:",property_animator_property),HOST_RECORD("setReversed:","v@:B",property_animator_reverse)
};
static struct MethodRecord host_percent_transition_methods[]={
    HOST_RECORD("startInteractiveTransition:","v@:@",percent_transition_start),HOST_RECORD("updateInteractiveTransition:","v@:d",percent_transition_update),
    HOST_RECORD("finishInteractiveTransition","v@:",percent_transition_finish),HOST_RECORD("cancelInteractiveTransition","v@:",percent_transition_finish),HOST_RECORD("percentComplete","d@:",percent_transition_progress)
};
static struct MethodRecord host_animation_methods[]={
    HOST_RECORD("copyWithZone:","@@:^v",layer_animation_copy),HOST_RECORD("duration","d@:",layer_animation_metric),HOST_RECORD("setDuration:","v@:d",layer_animation_set_metric),
    HOST_RECORD("beginTime","d@:",layer_animation_metric),HOST_RECORD("setBeginTime:","v@:d",layer_animation_set_metric),HOST_RECORD("timeOffset","d@:",layer_animation_metric),HOST_RECORD("setTimeOffset:","v@:d",layer_animation_set_metric),
    HOST_RECORD("speed","f@:",layer_animation_float),HOST_RECORD("setSpeed:","v@:f",layer_animation_set_float),HOST_RECORD("repeatCount","f@:",layer_animation_float),HOST_RECORD("setRepeatCount:","v@:f",layer_animation_set_float),
    HOST_RECORD("delegate","@@:",layer_animation_property),HOST_RECORD("setDelegate:","v@:@",layer_animation_set_property),HOST_RECORD("autoreverses","B@:",layer_animation_property),HOST_RECORD("setAutoreverses:","v@:B",layer_animation_set_property),
    HOST_RECORD("removedOnCompletion","B@:",layer_animation_property),HOST_RECORD("setRemovedOnCompletion:","v@:B",layer_animation_set_property),HOST_RECORD("timingFunction","@@:",layer_animation_property),HOST_RECORD("setTimingFunction:","v@:@",layer_animation_set_property)
};
static struct MethodRecord host_property_animation_methods[]={HOST_RECORD("keyPath","@@:",layer_animation_property),HOST_RECORD("setKeyPath:","v@:@",layer_animation_set_property)};
static struct MethodRecord host_basic_animation_methods[]={
    HOST_RECORD("fromValue","@@:",layer_animation_property),HOST_RECORD("setFromValue:","v@:@",layer_animation_set_property),HOST_RECORD("toValue","@@:",layer_animation_property),HOST_RECORD("setToValue:","v@:@",layer_animation_set_property),HOST_RECORD("byValue","@@:",layer_animation_property),HOST_RECORD("setByValue:","v@:@",layer_animation_set_property)
};
static struct MethodRecord host_keyframe_animation_methods[]={HOST_RECORD("values","@@:",layer_animation_property),HOST_RECORD("setValues:","v@:@",layer_animation_set_property),HOST_RECORD("keyTimes","@@:",layer_animation_property),HOST_RECORD("setKeyTimes:","v@:@",layer_animation_set_property)};
static struct MethodRecord host_animation_group_methods[]={HOST_RECORD("animations","@@:",layer_animation_property),HOST_RECORD("setAnimations:","v@:@",layer_animation_set_property)};
static struct MethodRecord host_spring_animation_methods[]={
    HOST_RECORD("mass","d@:",spring_metric),HOST_RECORD("setMass:","v@:d",spring_set_metric),HOST_RECORD("stiffness","d@:",spring_metric),HOST_RECORD("setStiffness:","v@:d",spring_set_metric),HOST_RECORD("damping","d@:",spring_metric),HOST_RECORD("setDamping:","v@:d",spring_set_metric),HOST_RECORD("initialVelocity","d@:",spring_metric),HOST_RECORD("setInitialVelocity:","v@:d",spring_set_metric),HOST_RECORD("settlingDuration","d@:",spring_metric)
};
#undef HOST_RECORD
static struct MethodRecord *host_extra_records(const char *name,unsigned *count) {
#define HOST_CLASS(cls,records) if(!strcmp(name,"_OBJC_CLASS_$_" cls)){*count=COUNT(records);return records;}
    HOST_CLASS("NSArray",host_array_methods) HOST_CLASS("NSMutableArray",host_mutable_array_methods)
    HOST_CLASS("NSDictionary",host_dictionary_methods) HOST_CLASS("NSMutableDictionary",host_mutable_dictionary_methods)
    HOST_CLASS("NSMethodSignature",host_signature_methods) HOST_CLASS("NSInvocation",host_invocation_methods)
    HOST_CLASS("ASIdentifierManager",host_advertising_methods)
    HOST_CLASS("UIViewPropertyAnimator",host_property_animator_methods) HOST_CLASS("UIPercentDrivenInteractiveTransition",host_percent_transition_methods)
    HOST_CLASS("CAAnimation",host_animation_methods) HOST_CLASS("CAPropertyAnimation",host_property_animation_methods)
    HOST_CLASS("CABasicAnimation",host_basic_animation_methods) HOST_CLASS("CAKeyframeAnimation",host_keyframe_animation_methods) HOST_CLASS("CASpringAnimation",host_spring_animation_methods)
    HOST_CLASS("CAAnimationGroup",host_animation_group_methods)
#undef HOST_CLASS
    return NULL;
}
