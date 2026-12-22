#ifndef ALOOP_DISPLAY_KMS_UAPI_H
#define ALOOP_DISPLAY_KMS_UAPI_H

#include <cstdint>
#include <sys/ioctl.h>

namespace aloop::kms {

struct GetCap { uint64_t capability; uint64_t value; };

struct CardResources {
    uint64_t fbIds, crtcIds, connectorIds, encoderIds;
    uint32_t countFbs, countCrtcs, countConnectors, countEncoders;
    uint32_t minWidth, maxWidth, minHeight, maxHeight;
};

struct ModeInfo {
    uint32_t clock;
    uint16_t hdisplay, hsyncStart, hsyncEnd, htotal, hskew;
    uint16_t vdisplay, vsyncStart, vsyncEnd, vtotal, vscan;
    uint32_t vrefresh, flags, type;
    char name[32];
};

struct Crtc {
    uint64_t setConnectors;
    uint32_t countConnectors, crtcId, fbId, x, y, gammaSize, modeValid;
    ModeInfo mode;
};

struct GetEncoder { uint32_t encoderId, encoderType, crtcId, possibleCrtcs, possibleClones; };

struct GetConnector {
    uint64_t encoders, modes, props, propValues;
    uint32_t countModes, countProps, countEncoders;
    uint32_t encoderId, connectorId, connectorType, connectorTypeId;
    uint32_t connection, mmWidth, mmHeight, subpixel, pad;
};

struct CreateDumb { uint32_t height, width, bpp, flags, handle, pitch; uint64_t size; };
struct MapDumb { uint32_t handle, pad; uint64_t offset; };
struct DestroyDumb { uint32_t handle; };

struct AddFb2 {
    uint32_t fbId, width, height, pixelFormat, flags;
    uint32_t handles[4], pitches[4], offsets[4];
    uint64_t modifier[4];
};

struct PageFlip { uint32_t crtcId, fbId, flags, reserved; uint64_t userData; };

struct Event { uint32_t type, length; };
struct VblankEvent { Event base; uint64_t userData; uint32_t seconds, micros, sequence, crtcId; };

constexpr uint64_t kCapDumbBuffer = 0x1;
constexpr uint64_t kCapTimestampMonotonic = 0x6;
constexpr uint32_t kConnected = 1;
constexpr uint32_t kModeTypePreferred = 1u << 3;
constexpr uint32_t kModeFlagInterlace = 1u << 4;
constexpr uint32_t kPageFlipEvent = 0x01;
constexpr uint32_t kEventFlipComplete = 0x02;
constexpr uint32_t kFormatRgb565 = 0x36314752;
constexpr uint32_t kFormatXrgb8888 = 0x34325258;

constexpr unsigned long kGetCap = _IOWR('d', 0x0c, GetCap);
constexpr unsigned long kSetMaster = _IO('d', 0x1e);
constexpr unsigned long kGetResources = _IOWR('d', 0xA0, CardResources);
constexpr unsigned long kSetCrtc = _IOWR('d', 0xA2, Crtc);
constexpr unsigned long kGetEncoder = _IOWR('d', 0xA6, GetEncoder);
constexpr unsigned long kGetConnector = _IOWR('d', 0xA7, GetConnector);
constexpr unsigned long kRemoveFb = _IOWR('d', 0xAF, unsigned int);
constexpr unsigned long kPageFlip = _IOWR('d', 0xB0, PageFlip);
constexpr unsigned long kCreateDumb = _IOWR('d', 0xB2, CreateDumb);
constexpr unsigned long kMapDumb = _IOWR('d', 0xB3, MapDumb);
constexpr unsigned long kDestroyDumb = _IOWR('d', 0xB4, DestroyDumb);
constexpr unsigned long kAddFb2 = _IOWR('d', 0xB8, AddFb2);

}

#endif
