// valid_objc_nsobject_inheritance.m
// Valid stock Objective-C. Banned in VeriObjC: inheritance from NSObject.
// Replacement: @owned freestanding classes.

@interface NSObject
@end

@interface LegacyAudioController : NSObject
- (int)sampleRate;
@end
