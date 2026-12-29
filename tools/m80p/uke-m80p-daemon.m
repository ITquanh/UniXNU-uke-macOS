// SPDX-License-Identifier: Apache-2.0
// Userland BLE HID fusion daemon for Xiaomi Focus Pen (M80p, 0022:4D80) on uke macOS 27.3 (16 KiB).
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOKit/hid/IOHIDManager.h>
#import <CoreGraphics/CoreGraphics.h>
#include <mach/mach_time.h>
#include <signal.h>
#include <stdio.h>
#include "UkeM80pProtocol.h"

static uint64_t gNowMs(void) {
    static mach_timebase_info_data_t tb = {0, 0};
    if (tb.denom == 0) mach_timebase_info(&tb);
    return (mach_absolute_time() * tb.numer / tb.denom) / 1000000ULL;
}

@interface UkeM80pBridge : NSObject
@property (nonatomic, assign) IOHIDManagerRef hidManager;
@property (nonatomic, assign) io_service_t hidService;
@property (nonatomic, assign) uint64_t report5Count;
@property (nonatomic, assign) uint64_t report2Count;
@property (nonatomic, assign) uint16_t lastPressure;
@property (nonatomic, assign) uint64_t lastSendMs;
@property (nonatomic, assign) BOOL verbose;
- (BOOL)start;
- (void)stop;
@end

@implementation UkeM80pBridge {
    struct uke_m80p_btn_state _btn;
    uint8_t _reportBuf[64];
    NSTimer *_tickTimer;
}

- (instancetype)init {
    self = [super init];
    if (self) uke_m80p_btn_init(&_btn);
    return self;
}

- (io_service_t)ensureKernelService {
    if (_hidService != IO_OBJECT_NULL) return _hidService;
    CFMutableDictionaryRef match = IOServiceMatching("NativeHidInput");
    if (!match) return IO_OBJECT_NULL;
    io_iterator_t it = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &it) == KERN_SUCCESS) {
        io_service_t svc;
        while ((svc = IOIteratorNext(it)) != IO_OBJECT_NULL) {
            CFTypeRef prop = IORegistryEntryCreateCFProperty(svc, CFSTR("UkeM80pStylus"), kCFAllocatorDefault, 0);
            if (prop) {
                CFRelease(prop);
                _hidService = svc;
                break;
            }
            IOObjectRelease(svc);
        }
        IOObjectRelease(it);
    }
    return _hidService;
}

- (void)writeKernelProp:(CFStringRef)key value:(uint32_t)val {
    io_service_t svc = [self ensureKernelService];
    if (svc == IO_OBJECT_NULL) return;
    CFNumberRef num = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &val);
    if (!num) return;
    kern_return_t kr = IORegistryEntrySetCFProperty(svc, key, num);
    CFRelease(num);
    if (kr != KERN_SUCCESS) {
        IOObjectRelease(_hidService);
        _hidService = IO_OBJECT_NULL;
    }
}

- (void)postKeyCombo:(CGKeyCode)keyCode flags:(CGEventFlags)flags {
    CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    CGEventRef down = CGEventCreateKeyboardEvent(src, keyCode, true);
    CGEventRef up   = CGEventCreateKeyboardEvent(src, keyCode, false);
    if (down && up) {
        CGEventSetFlags(down, flags);
        CGEventSetFlags(up, flags);
        CGEventPost(kCGHIDEventTap, down);
        CGEventPost(kCGHIDEventTap, up);
    }
    if (down) CFRelease(down);
    if (up) CFRelease(up);
    if (src) CFRelease(src);
}

- (void)postRightClickAtCursor {
    CGEventRef cur = CGEventCreate(NULL);
    CGPoint pt = cur ? CGEventGetLocation(cur) : CGPointZero;
    if (cur) CFRelease(cur);
    CGEventRef down = CGEventCreateMouseEvent(NULL, kCGEventRightMouseDown, pt, kCGMouseButtonRight);
    CGEventRef up   = CGEventCreateMouseEvent(NULL, kCGEventRightMouseUp, pt, kCGMouseButtonRight);
    if (down && up) {
        CGEventPost(kCGHIDEventTap, down);
        CGEventPost(kCGHIDEventTap, up);
    }
    if (down) CFRelease(down);
    if (up) CFRelease(up);
}

- (void)executeAction:(enum uke_m80p_action)act {
    switch (act) {
        case UKE_M80P_ACT_RIGHT_CLICK:
            if (_verbose) fprintf(stderr, "[m80p] lower short tap -> right click\n");
            [self postRightClickAtCursor];
            break;
        case UKE_M80P_ACT_UNDO_CMD_Z:
            if (_verbose) fprintf(stderr, "[m80p] middle press -> Cmd+Z\n");
            [self postKeyCombo:6 flags:kCGEventFlagMaskCommand];
            break;
        case UKE_M80P_ACT_SCREENSHOT_AREA:
            if (_verbose) fprintf(stderr, "[m80p] focus short tap -> Cmd+Shift+4\n");
            [self postKeyCombo:21 flags:(kCGEventFlagMaskCommand | kCGEventFlagMaskShift)];
            break;
        default:
            break;
    }
}

- (void)handleReport:(const uint8_t *)bytes length:(CFIndex)len {
    if (!bytes || len <= 0) return;
    const uint64_t now = gNowMs();
    const uint8_t rid = bytes[0];
    if (rid == UKE_M80P_REPORT_PRESSURE) {
        uint16_t rawP = 0;
        uint32_t kprop = 0;
        if (uke_m80p_parse_pressure_report(bytes, (size_t)len, &rawP, &kprop)) {
            _report5Count++;
            if (rawP != _lastPressure || (now - _lastSendMs) >= 50ULL) {
                _lastPressure = rawP;
                _lastSendMs = now;
                [self writeKernelProp:CFSTR("uke-m80p-pressure") value:kprop];
            }
        }
    } else if (rid == UKE_M80P_REPORT_KEYS) {
        _report2Count++;
        int barrelChanged = 0;
        enum uke_m80p_action act = uke_m80p_handle_key_report(&_btn, bytes, (size_t)len, now, &barrelChanged);
        if (barrelChanged) {
            if (_verbose) fprintf(stderr, "[m80p] barrel mode -> %u\n", _btn.barrel_mode);
            [self writeKernelProp:CFSTR("uke-m80p-barrel") value:_btn.barrel_mode];
        }
        if (act != UKE_M80P_ACT_NONE) [self executeAction:act];
    } else if (rid == UKE_M80P_REPORT_MOUSE) {
        uke_m80p_note_air_mouse_motion(&_btn, bytes, (size_t)len);
    }
}

static void onInputReport(void *ctx, IOReturn res, void *sender, IOHIDReportType type,
                          uint32_t reportID, uint8_t *report, CFIndex reportLength) {
    (void)sender; (void)reportID;
    if (res != kIOReturnSuccess || type != kIOHIDReportTypeInput || !ctx) return;
    [(__bridge UkeM80pBridge *)ctx handleReport:report length:reportLength];
}

static void onDeviceMatched(void *ctx, IOReturn res, void *sender, IOHIDDeviceRef dev) {
    (void)res; (void)sender;
    UkeM80pBridge *bridge = (__bridge UkeM80pBridge *)ctx;
    if (!bridge || !dev) return;
    fprintf(stderr, "[m80p] matched Xiaomi Focus Pen (0022:4D80)\n");
    IOHIDDeviceRegisterInputReportCallback(dev, bridge->_reportBuf, sizeof(bridge->_reportBuf), onInputReport, ctx);
}

static void onDeviceRemoved(void *ctx, IOReturn res, void *sender, IOHIDDeviceRef dev) {
    (void)res; (void)sender; (void)dev;
    UkeM80pBridge *bridge = (__bridge UkeM80pBridge *)ctx;
    if (!bridge) return;
    fprintf(stderr, "[m80p] Xiaomi Focus Pen disconnected, clearing pressure/barrel\n");
    uke_m80p_btn_init(&bridge->_btn);
    bridge.lastPressure = 0;
    [bridge writeKernelProp:CFSTR("uke-m80p-pressure") value:0];
    [bridge writeKernelProp:CFSTR("uke-m80p-barrel") value:UKE_M80P_BARREL_NONE];
}

- (void)onTick:(NSTimer *)timer {
    (void)timer;
    if (uke_m80p_btn_tick(&_btn, gNowMs())) {
        if (_verbose) fprintf(stderr, "[m80p] lower long hold -> temporary eraser\n");
        [self writeKernelProp:CFSTR("uke-m80p-barrel") value:_btn.barrel_mode];
    }
}

- (BOOL)start {
    _hidManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!_hidManager) return NO;
    NSDictionary *match = @{ @(kIOHIDVendorIDKey): @(UKE_M80P_VID), @(kIOHIDProductIDKey): @(UKE_M80P_PID) };
    IOHIDManagerSetDeviceMatching(_hidManager, (__bridge CFDictionaryRef)match);
    IOHIDManagerRegisterDeviceMatchingCallback(_hidManager, onDeviceMatched, (__bridge void *)self);
    IOHIDManagerRegisterDeviceRemovalCallback(_hidManager, onDeviceRemoved, (__bridge void *)self);
    IOHIDManagerScheduleWithRunLoop(_hidManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOReturn rc = IOHIDManagerOpen(_hidManager, kIOHIDOptionsTypeNone);
    if (rc != kIOReturnSuccess) { fprintf(stderr, "[m80p] IOHIDManagerOpen failed: 0x%x\n", rc); return NO; }
    _tickTimer = [NSTimer scheduledTimerWithTimeInterval:0.03 target:self selector:@selector(onTick:) userInfo:nil repeats:YES];
    fprintf(stderr, "[m80p] daemon started (kernel_svc=%s)\n", [self ensureKernelService] != IO_OBJECT_NULL ? "online" : "waiting");
    return YES;
}

- (void)stop {
    [_tickTimer invalidate]; _tickTimer = nil;
    [self writeKernelProp:CFSTR("uke-m80p-pressure") value:0];
    [self writeKernelProp:CFSTR("uke-m80p-barrel") value:UKE_M80P_BARREL_NONE];
    if (_hidManager) { IOHIDManagerClose(_hidManager, kIOHIDOptionsTypeNone); CFRelease(_hidManager); _hidManager = NULL; }
    if (_hidService != IO_OBJECT_NULL) { IOObjectRelease(_hidService); _hidService = IO_OBJECT_NULL; }
}

@end

static UkeM80pBridge *gBridge = nil;
static void onSignal(int sig) { (void)sig; [gBridge stop]; CFRunLoopStop(CFRunLoopGetMain()); }

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        BOOL verbose = NO;
        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) verbose = YES;
            if (strcmp(argv[i], "--status") == 0) {
                UkeM80pBridge *probe = [UkeM80pBridge new];
                io_service_t svc = [probe ensureKernelService];
                printf("UkeM80pStylus kernel service: %s\n", svc != IO_OBJECT_NULL ? "FOUND" : "NOT FOUND (check boot-arg uke-m80p=1)");
                return svc != IO_OBJECT_NULL ? 0 : 1;
            }
        }
        gBridge = [UkeM80pBridge new];
        gBridge.verbose = verbose;
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
        if (![gBridge start]) return 1;
        CFRunLoopRun();
        [gBridge stop];
    }
    return 0;
}
