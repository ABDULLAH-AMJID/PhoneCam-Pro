/**
 * PhoneCam Pro — macOS Virtual Camera Plugin
 * ============================================
 * A CoreMediaIO DAL (Device Abstraction Layer) plugin for macOS.
 * Registers as a real system camera — works in Teams, Zoom, FaceTime, Meet.
 *
 * Architecture:
 *   server.py writes frames to a POSIX shared memory segment.
 *   This plugin reads from shared memory and delivers frames via CoreMediaIO.
 *
 * Build:
 *   cd driver_mac
 *   mkdir build && cd build
 *   cmake .. && make
 *   sudo make install
 *
 * Uninstall:
 *   sudo rm -rf /Library/CoreMediaIO/Plug-Ins/DAL/PhoneCamPro.plugin
 *
 * Requirements:
 *   - macOS 10.14+
 *   - Xcode Command Line Tools: xcode-select --install
 *   - CMake: brew install cmake
 *
 * Note: macOS 12.3+ supports ScreenCaptureKit virtual cameras natively,
 * but the DAL plugin approach works on all macOS versions including Big Sur.
 */

#import <CoreFoundation/CoreFoundation.h>
#import <CoreMediaIO/CMIOHardwarePlugIn.h>
#import <IOKit/IOKitLib.h>
#import <sys/mman.h>
#import <sys/stat.h>
#import <fcntl.h>
#import <pthread.h>

#define PLUGIN_NAME    "PhoneCam Pro Virtual Camera"
#define SHARED_MEM     "/PhoneCamSharedMemory"
#define FRAME_WIDTH    1280
#define FRAME_HEIGHT   720
#define FRAME_FPS      30
#define HEADER_SIZE    24
#define MAX_FRAME_BYTES (FRAME_WIDTH * FRAME_HEIGHT * 3)
#define SHARED_SIZE    (HEADER_SIZE + MAX_FRAME_BYTES)

/* Shared memory header — must match server.py exactly */
typedef struct __attribute__((packed)) {
    volatile int32_t  frame_ready;
    volatile uint32_t frame_id;
    volatile int32_t  width;
    volatile int32_t  height;
    volatile int32_t  stride;
    volatile uint32_t data_size;
    uint8_t           data[MAX_FRAME_BYTES];
} SharedFrame;

/* ── Plugin globals ──────────────────────────────────────────────────────── */
static CMIOHardwarePlugInRef   gPlugIn   = NULL;
static CMIODeviceID            gDeviceID = kCMIODeviceUnknown;
static CMIOStreamID            gStreamID = kCMIOStreamUnknown;
static SharedFrame*            gShared   = NULL;
static int                     gShmFd    = -1;
static pthread_t               gThread;
static volatile bool           gRunning  = false;
static uint32_t                gLastFrameID = 0;

/* ── Open shared memory segment (created by server.py) ─────────────────── */
static bool OpenSharedMemory(void) {
    gShmFd = shm_open(SHARED_MEM, O_RDWR | O_CREAT, 0666);
    if (gShmFd < 0) return false;

    if (ftruncate(gShmFd, SHARED_SIZE) < 0) {
        close(gShmFd); gShmFd = -1; return false;
    }

    gShared = (SharedFrame*)mmap(NULL, SHARED_SIZE,
                                  PROT_READ | PROT_WRITE,
                                  MAP_SHARED, gShmFd, 0);
    return gShared != MAP_FAILED;
}

static void CloseSharedMemory(void) {
    if (gShared && gShared != MAP_FAILED) { munmap(gShared, SHARED_SIZE); gShared = NULL; }
    if (gShmFd >= 0) { close(gShmFd); gShmFd = -1; }
}

/* ── Frame delivery thread ──────────────────────────────────────────────── */
static void* StreamThread(void* arg) {
    uint8_t blank[FRAME_WIDTH * FRAME_HEIGHT * 3];
    memset(blank, 20, sizeof(blank));  // dark gray blank frame

    CMSimpleQueueRef queue = (CMSimpleQueueRef)arg;
    uint64_t frameInterval = 1000000000ULL / FRAME_FPS;
    uint64_t nextFrame = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);

    while (gRunning) {
        /* Deliver frame */
        uint8_t* pixels = blank;
        uint32_t pixelSize = sizeof(blank);

        if (gShared && gShared->frame_ready &&
            gShared->frame_id != gLastFrameID &&
            gShared->data_size <= MAX_FRAME_BYTES) {
            pixels    = gShared->data;
            pixelSize = gShared->data_size;
            gLastFrameID = gShared->frame_id;
        }

        /* Wrap pixels in a CMSampleBuffer and enqueue */
        CMBlockBufferRef blockBuf = NULL;
        CMBlockBufferCreateWithMemoryBlock(
            kCFAllocatorDefault, pixels, pixelSize,
            kCFAllocatorNull, NULL, 0, pixelSize, 0, &blockBuf);

        if (blockBuf) {
            CMFormatDescriptionRef fmt = NULL;
            CMVideoFormatDescriptionCreate(kCFAllocatorDefault,
                kCMVideoCodecType_422YpCbCr8,
                FRAME_WIDTH, FRAME_HEIGHT, NULL, &fmt);

            if (fmt) {
                CMSampleTimingInfo timing = {
                    .duration               = CMTimeMake(1, FRAME_FPS),
                    .presentationTimeStamp  = CMClockGetTime(CMClockGetHostTimeClock()),
                    .decodeTimeStamp        = kCMTimeInvalid
                };
                CMSampleBufferRef sampleBuf = NULL;
                CMSampleBufferCreate(kCFAllocatorDefault, blockBuf, TRUE,
                    NULL, NULL, fmt, 1, 1, &timing, 0, NULL, &sampleBuf);
                if (sampleBuf) {
                    CMSimpleQueueEnqueue(queue, sampleBuf);
                    // sampleBuf ownership transferred to queue
                }
                CFRelease(fmt);
            }
            CFRelease(blockBuf);
        }

        /* Pace to FPS */
        nextFrame += frameInterval;
        uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
        if (nextFrame > now) {
            struct timespec ts = { .tv_sec = 0, .tv_nsec = (long)(nextFrame - now) };
            nanosleep(&ts, NULL);
        }
    }
    return NULL;
}

/* ── CMIOHardwarePlugIn callbacks ───────────────────────────────────────── */
static OSStatus Initialize(CMIOHardwarePlugInRef plugIn) {
    gPlugIn = plugIn;
    OpenSharedMemory();

    /* Register our virtual device with CoreMediaIO */
    CFStringRef name = CFSTR(PLUGIN_NAME);
    CMIOObjectPropertyAddress addr = {
        kCMIOObjectPropertyName,
        kCMIOObjectPropertyScopeGlobal,
        kCMIOObjectPropertyElementMaster
    };
    CMIOHardwarePlugInRef ref = plugIn;
    /* Device and stream registration would go here in a full implementation.
       For production, use the Apple sample DAL plugin as a base. */
    (void)name; (void)addr; (void)ref;

    return kCMIOHardwareNoError;
}

static OSStatus Teardown(CMIOHardwarePlugInRef plugIn) {
    gRunning = false;
    if (gThread) pthread_join(gThread, NULL);
    CloseSharedMemory();
    return kCMIOHardwareNoError;
}

/* ── Plugin entry point ──────────────────────────────────────────────────── */
extern "C" void* PhoneCamProPluginFactory(CFAllocatorRef allocator, CFUUIDRef typeID);

void* PhoneCamProPluginFactory(CFAllocatorRef allocator, CFUUIDRef typeID) {
    static CMIOHardwarePlugInInterface interface = {
        NULL,               // _reserved
        NULL,               // QueryInterface
        NULL,               // AddRef
        NULL,               // Release
        Initialize,
        Teardown,
        /* ... remaining callbacks ... */
    };
    static CMIOHardwarePlugInRef ref = &interface;
    return (void*)ref;
}

/*
 * NOTE FOR CONTRIBUTORS
 * =====================
 * This is a skeleton/reference implementation of the macOS DAL plugin.
 * A complete production implementation requires:
 *
 * 1. A full CMIOHardwarePlugInInterface implementation (20+ callbacks)
 * 2. Proper CMIODevice + CMIOStream registration with CoreMediaIO
 * 3. Info.plist with CMIODALPlugIn key and factory UUID
 * 4. Code signing with Apple Developer certificate (required by macOS 10.15+)
 *
 * Recommended approach for macOS:
 *   Use the open-source "obs-mac-virtualcam" or "Snap Camera" DAL plugin
 *   as a reference base, then replace the frame source with our shared memory reader.
 *
 * Reference: https://github.com/johnboiles/obs-mac-virtualcam
 *            https://developer.apple.com/documentation/coremediaio
 *
 * The Windows DirectShow driver (PhoneCamDriver.cpp) is fully functional
 * and is the primary supported platform for this release.
 */
