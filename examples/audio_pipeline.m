#include "veriobjc_runtime.h"

// Flat, contiguous packet structure (Zero Base Tax)
typedef struct {
    uint32_t stream_id;
    uint32_t payload_len;
    float    gain;
} AudioPacket;

// Freestanding Objective-C root class protecting @private filter decay state
__attribute__((objc_root_class))
@interface AudioSynthesizer {
@private
    float decay_factor;
}
- (void)initWithDecay:(float)decay;
- (void)processPacket:(AudioPacket *)packet;
- (float)calculatePeakGain:(const AudioPacket *)packet;
@end

@implementation AudioSynthesizer
- (void)initWithDecay:(float)decay {
    self->decay_factor = decay;
}

- (void)processPacket:(AudioPacket *)packet {
    if (!packet) {
        return;
    }
    packet->gain = packet->gain * self->decay_factor;
}

- (float)calculatePeakGain:(const AudioPacket *)packet {
    if (!packet) {
        return 0.0f;
    }
    return packet->gain;
}
@end

// Example entry function showcasing scoped data stacks and nominal messaging
void run_audio_pipeline(struct veriobjc_stack *stack, AudioSynthesizer *synth) {
    if (!stack || !synth) {
        return;
    }
    [synth initWithDecay:0.95f];

    VERIOBJC_SCOPED_STACK(stack);

    AudioPacket *pkt = (AudioPacket *)veriobjc_stack_alloc(stack, sizeof(AudioPacket));
    if (!pkt) {
        return;
    }

    pkt->stream_id = 101;
    pkt->payload_len = 512;
    pkt->gain = 1.0f;

    [synth processPacket:pkt];
}
