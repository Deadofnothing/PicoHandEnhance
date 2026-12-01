#pragma once

// Binary-compatible C/C++ ABI definitions for PICO 4 Pro (OS 5.13.7) Hand Tracking.
//
// Reverse-engineered and verified against:
//   - libpvrtrackingservice_orig.so  (caller of libHandTracking.so exports)
//   - libHandTracking.so             (build "HAND 1.0.0.372 7657c09")
//   - libpico_hand_tracking.client.so (unstripped DWARF: pico_hand_interface.h)
//   - libExposureImageProcess.so     (reader of Tianti SHM "HandDetectToSlam")
//   - libtianti_shm_dynamic.so       (unstripped DWARF: waterdrop::NamedSharedMemory*)
//
// Target ABI: aarch64-linux-android (LP64, Android NDK libc++ / std::__ndk1 or std::__1).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// ============================================================================
// 1. Camera Frame Input ABI (libpvrtrackingservice -> libHandTracking)
// ============================================================================

namespace pvr {

// Physical camera mapping packed by AlgorithmManager::notifyFrameAvailable:
//   frames[0]: camera_id = 0 -> cam0 (upper_left)
//   frames[1]: camera_id = 3 -> cam1 (upper_right)
//   frames[2]: camera_id = 4 -> cam2 (lower_right)
//   frames[3]: camera_id = 5 -> cam3 (lower_left)
inline constexpr uint8_t kCameraIdUpperLeft  = 0;
inline constexpr uint8_t kCameraIdUpperRight = 3;
inline constexpr uint8_t kCameraIdLowerRight = 4;
inline constexpr uint8_t kCameraIdLowerLeft  = 5;

inline constexpr uint32_t kCameraCount       = 4;
inline constexpr uint32_t kCameraWidth       = 640;
inline constexpr uint32_t kCameraHeight      = 480;
inline constexpr uint32_t kCameraFrameBytes  = kCameraWidth * kCameraHeight; // 307200 (0x4B000)
inline constexpr uint32_t kCameraFormatGray8 = 36; // format == 32 is rejected by libHandTracking

struct alg_frame_item_t {
    uint8_t  camera_id;   // +0x00: hardware camera id (0, 3, 4, 5)
    uint8_t  pad_01[3];   // +0x01: alignment padding
    uint32_t width;       // +0x04: 640
    uint32_t height;      // +0x08: 480
    uint32_t format;      // +0x0C: 36 (8-bit monochrome); 32 rejected
    uint32_t type;        // +0x10: frame/stream type tag
    uint32_t exposure;    // +0x14: exposure value (us / driver units)
    uint32_t gain;        // +0x18: sensor analog gain
    uint32_t pad_1c;      // +0x1C: alignment padding
    int64_t  timestamp;   // +0x20: sensor timestamp (ns)
    int64_t  qtime;       // +0x28: QTIMER/monotonic timestamp (ns), used for sync & pose interp
    int64_t  frame_num;   // +0x30: monotonically increasing frame index
    uint32_t size;        // +0x38: payload byte size (307200)
    uint32_t pad_3c;      // +0x3C: alignment padding
    uint8_t* data;        // +0x40: pointer to width*height 8-bit grayscale image buffer
};

} // namespace pvr

#if defined(__LP64__) || defined(__aarch64__) || defined(__x86_64__)
static_assert(sizeof(pvr::alg_frame_item_t) == 0x48, "pvr::alg_frame_item_t size mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, camera_id) == 0x00, "camera_id offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, width)     == 0x04, "width offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, height)    == 0x08, "height offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, format)    == 0x0C, "format offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, type)      == 0x10, "type offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, exposure)  == 0x14, "exposure offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, gain)      == 0x18, "gain offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, timestamp) == 0x20, "timestamp offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, qtime)     == 0x28, "qtime offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, frame_num) == 0x30, "frame_num offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, size)      == 0x38, "size offset mismatch");
static_assert(offsetof(pvr::alg_frame_item_t, data)      == 0x40, "data offset mismatch");
#endif

// ============================================================================
// 2. SLAM Head Pose & Coordinate Offset ABI
// ============================================================================

// Exact DWARF enum from pico_hand_interface.h (note original spelling INITILIZATION_IN_PROGRESS).
enum PoseErrorType : uint32_t {
    BRIGHT_LIGHT_ERROR        = 1u,
    LOW_LIGHT_ERROR           = 2u,
    LOW_FEATURE_COUNT_ERROR   = 4u,
    CAMERA_CALIBRATION_ERROR  = 8u,
    RELOCATION_IN_PROGRESS    = 16u,
    INITILIZATION_IN_PROGRESS = 32u,
    NO_CAMERA_ERROR           = 64u,
    NO_IMU_ERROR              = 128u,
    IMU_JITTER_ERROR          = 256u,
    UNKNOWN_ERROR             = 512u,
};

// Exact DWARF struct from pico_hand_interface.h (0x70 = 112 bytes).
// Quaternion order is (rw, rx, ry, rz) = (w, x, y, z) in double precision.
struct six_dof_t {
    int64_t       timestamp;         // +0x00: timestamp (ns, qtime domain)
    double        x;                 // +0x08: position X (meters)
    double        y;                 // +0x10: position Y (meters)
    double        z;                 // +0x18: position Z (meters)
    double        rw;                // +0x20: quaternion W
    double        rx;                // +0x28: quaternion X
    double        ry;                // +0x30: quaternion Y
    double        rz;                // +0x38: quaternion Z
    uint8_t       type;              // +0x40: pose mode (0 = 3DoF / raw IMU-offset unapplied, non-zero = 6DoF)
    uint8_t       confidence;        // +0x41: SLAM tracking confidence
    uint8_t       pad_42[2];         // +0x42: alignment padding
    PoseErrorType error;             // +0x44: PoseErrorType bitmask
    double        plane_height;      // +0x48: ground plane height
    uint8_t       plane_status;      // +0x50
    uint8_t       relocation_status; // +0x51
    uint8_t       reserved[24];      // +0x52..+0x69
    uint8_t       pad_6a[6];         // +0x6A..+0x6F: tail padding to 8-byte alignment
};

static_assert(sizeof(six_dof_t) == 0x70, "six_dof_t size mismatch");
static_assert(offsetof(six_dof_t, timestamp)         == 0x00, "six_dof_t::timestamp offset mismatch");
static_assert(offsetof(six_dof_t, x)                 == 0x08, "six_dof_t::x offset mismatch");
static_assert(offsetof(six_dof_t, y)                 == 0x10, "six_dof_t::y offset mismatch");
static_assert(offsetof(six_dof_t, z)                 == 0x18, "six_dof_t::z offset mismatch");
static_assert(offsetof(six_dof_t, rw)                == 0x20, "six_dof_t::rw offset mismatch");
static_assert(offsetof(six_dof_t, rx)                == 0x28, "six_dof_t::rx offset mismatch");
static_assert(offsetof(six_dof_t, ry)                == 0x30, "six_dof_t::ry offset mismatch");
static_assert(offsetof(six_dof_t, rz)                == 0x38, "six_dof_t::rz offset mismatch");
static_assert(offsetof(six_dof_t, type)              == 0x40, "six_dof_t::type offset mismatch");
static_assert(offsetof(six_dof_t, confidence)        == 0x41, "six_dof_t::confidence offset mismatch");
static_assert(offsetof(six_dof_t, error)             == 0x44, "six_dof_t::error offset mismatch");
static_assert(offsetof(six_dof_t, plane_height)      == 0x48, "six_dof_t::plane_height offset mismatch");
static_assert(offsetof(six_dof_t, plane_status)      == 0x50, "six_dof_t::plane_status offset mismatch");
static_assert(offsetof(six_dof_t, relocation_status) == 0x51, "six_dof_t::relocation_status offset mismatch");
static_assert(offsetof(six_dof_t, reserved)          == 0x52, "six_dof_t::reserved offset mismatch");

// SLAM ring-buffer record passed by reference into inputImageForHandTrackingProcess.
// Total size verified from PVR::newTracker::getMatchPose (memcpy 0x170) and ring metadata (368 B).
// The leading 0x48 bytes match six_dof_t; offsets +0x148..+0x15F are read by libHandTracking.so
// only when (type == 0) to compensate head/neck offset.
struct algo_result_t {
    int64_t       timestamp;         // +0x00: timestamp (ns, qtime domain)
    double        x;                 // +0x08: position X (meters)
    double        y;                 // +0x10: position Y (meters)
    double        z;                 // +0x18: position Z (meters)
    double        rw;                // +0x20: quaternion W
    double        rx;                // +0x28: quaternion X
    double        ry;                // +0x30: quaternion Y
    double        rz;                // +0x38: quaternion Z
    uint8_t       type;              // +0x40: 0 triggers IMU-to-head + neck offset compensation
    uint8_t       confidence;        // +0x41: SLAM confidence
    uint8_t       pad_42[2];         // +0x42
    PoseErrorType error;             // +0x44: PoseErrorType bitmask
    uint8_t       opaque_48[0x100];  // +0x48..+0x147: SLAM velocity/accel/bias/status fields
    double        head_offset_0;     // +0x148 (328): read by libHandTracking when type == 0 (mapped to +Y)
    double        head_offset_1;     // +0x150 (336): read by libHandTracking when type == 0 (mapped to -X)
    double        head_offset_2;     // +0x158 (344): read by libHandTracking when type == 0 (mapped to -Z)
    uint8_t       opaque_160[0x10];  // +0x160..+0x16F
};

static_assert(sizeof(algo_result_t) == 0x170, "algo_result_t size mismatch");
static_assert(offsetof(algo_result_t, timestamp)     == 0x00,  "algo_result_t::timestamp offset mismatch");
static_assert(offsetof(algo_result_t, x)             == 0x08,  "algo_result_t::x offset mismatch");
static_assert(offsetof(algo_result_t, y)             == 0x10,  "algo_result_t::y offset mismatch");
static_assert(offsetof(algo_result_t, z)             == 0x18,  "algo_result_t::z offset mismatch");
static_assert(offsetof(algo_result_t, rw)            == 0x20,  "algo_result_t::rw offset mismatch");
static_assert(offsetof(algo_result_t, rx)            == 0x28,  "algo_result_t::rx offset mismatch");
static_assert(offsetof(algo_result_t, ry)            == 0x30,  "algo_result_t::ry offset mismatch");
static_assert(offsetof(algo_result_t, rz)            == 0x38,  "algo_result_t::rz offset mismatch");
static_assert(offsetof(algo_result_t, type)          == 0x40,  "algo_result_t::type offset mismatch");
static_assert(offsetof(algo_result_t, confidence)    == 0x41,  "algo_result_t::confidence offset mismatch");
static_assert(offsetof(algo_result_t, error)         == 0x44,  "algo_result_t::error offset mismatch");
static_assert(offsetof(algo_result_t, head_offset_0) == 0x148, "algo_result_t::head_offset_0 offset mismatch");
static_assert(offsetof(algo_result_t, head_offset_1) == 0x150, "algo_result_t::head_offset_1 offset mismatch");
static_assert(offsetof(algo_result_t, head_offset_2) == 0x158, "algo_result_t::head_offset_2 offset mismatch");

// ============================================================================
// 3. Hand State Output ABI (libHandTracking -> libpvrtrackingservice -> client)
// ============================================================================

enum TrackingConfidence : uint32_t {
    pvrConfidence_LOW  = 0u,
    pvrConfidence_HIGH = 1u,
};

enum SkeletonType : int32_t {
    None      = -1,
    HandLeft  = 0,
    HandRight = 1,
};

enum HandClickType : int32_t {
    null_click  = -1,
    fist_click  = 0,  // reported as "knock" in checkClickValid
    pinch_click = 1,  // reported as "knead" in checkClickValid
};

enum HandPoseType : int32_t {
    invalid        = -1,
    normal         = 0,
    template_in    = 1,
    template_enter = 2,
};

// OpenXR XR_EXT_hand_tracking 26-joint enum (verbatim from DWARF).
enum XrHandJointEXT : uint32_t {
    XR_HAND_JOINT_PALM_EXT                = 0u,
    XR_HAND_JOINT_WRIST_EXT               = 1u,
    XR_HAND_JOINT_THUMB_METACARPAL_EXT    = 2u,
    XR_HAND_JOINT_THUMB_PROXIMAL_EXT      = 3u,
    XR_HAND_JOINT_THUMB_DISTAL_EXT        = 4u,
    XR_HAND_JOINT_THUMB_TIP_EXT           = 5u,
    XR_HAND_JOINT_INDEX_METACARPAL_EXT    = 6u,
    XR_HAND_JOINT_INDEX_PROXIMAL_EXT      = 7u,
    XR_HAND_JOINT_INDEX_INTERMEDIATE_EXT  = 8u,
    XR_HAND_JOINT_INDEX_DISTAL_EXT        = 9u,
    XR_HAND_JOINT_INDEX_TIP_EXT           = 10u,
    XR_HAND_JOINT_MIDDLE_METACARPAL_EXT   = 11u,
    XR_HAND_JOINT_MIDDLE_PROXIMAL_EXT     = 12u,
    XR_HAND_JOINT_MIDDLE_INTERMEDIATE_EXT = 13u,
    XR_HAND_JOINT_MIDDLE_DISTAL_EXT       = 14u,
    XR_HAND_JOINT_MIDDLE_TIP_EXT          = 15u,
    XR_HAND_JOINT_RING_METACARPAL_EXT     = 16u,
    XR_HAND_JOINT_RING_PROXIMAL_EXT       = 17u,
    XR_HAND_JOINT_RING_INTERMEDIATE_EXT   = 18u,
    XR_HAND_JOINT_RING_DISTAL_EXT         = 19u,
    XR_HAND_JOINT_RING_TIP_EXT            = 20u,
    XR_HAND_JOINT_LITTLE_METACARPAL_EXT   = 21u,
    XR_HAND_JOINT_LITTLE_PROXIMAL_EXT     = 22u,
    XR_HAND_JOINT_LITTLE_INTERMEDIATE_EXT = 23u,
    XR_HAND_JOINT_LITTLE_DISTAL_EXT       = 24u,
    XR_HAND_JOINT_LITTLE_TIP_EXT          = 25u,
    XR_HAND_JOINT_MAX_ENUM_EXT            = 0x7FFFFFFFu,
};

inline constexpr size_t kHandJointCount = 26;
inline constexpr float  kDefaultJointRadiusMeters = 0.015f; // 0x3C75C28F

// HandState::Status bitmask (verified in libHandTracking::Output & PXR::LoggingHelper::toString).
namespace HandStatusBits {
inline constexpr uint16_t kHandTracked            = 0x0001u; // bit 0: hand detected & tracked
inline constexpr uint16_t kInputStateValid        = 0x0002u; // bit 1: click / pinch active ("clicked")
inline constexpr uint16_t kRayValid               = 0x0004u; // bit 2: PointerPose ray valid
inline constexpr uint16_t kSystemGestureInProgress = 0x0040u; // bit 6: palm-facing system gesture (read by GestureState::fillGestures)
inline constexpr uint16_t kFistGesture            = 0x1000u; // bit 12: fist gesture active
inline constexpr uint16_t kReleaseGesture         = 0x2000u; // bit 13: release gesture active
} // namespace HandStatusBits

// HandJointsLocation::locationFlags bitmask (matches OpenXR XrSpaceLocationFlags).
namespace HandJointLocationBits {
inline constexpr uint64_t kOrientationValid   = 0x01ull;
inline constexpr uint64_t kPositionValid      = 0x02ull;
inline constexpr uint64_t kOrientationTracked = 0x04ull;
inline constexpr uint64_t kPositionTracked    = 0x08ull;
inline constexpr uint64_t kAllValidTracked    = 0x0Full; // written to all 26 BonePose entries by stock libHandTracking
} // namespace HandJointLocationBits

// Single-precision quaternion in (x, y, z, w) order (note: differs from six_dof_t's rw,rx,ry,rz!).
struct Quatf {
    float x; // +0x00
    float y; // +0x04
    float z; // +0x08
    float w; // +0x0C
};

struct Vectf {
    float x; // +0x00
    float y; // +0x04
    float z; // +0x08
};

struct Posef {
    Quatf Orientation; // +0x00 (16 B)
    Vectf Position;    // +0x10 (12 B)
};

struct HandJointsLocation {
    uint64_t locationFlags; // +0x00: HandJointLocationBits (0x0F when tracked)
    Posef    pose;          // +0x08: world-space joint pose (OpenXR RH: +X Right, +Y Up, -Z Forward)
    float    radius;        // +0x24: joint sphere radius in meters (stock writes 0.015f)
};

static_assert(sizeof(Quatf) == 0x10, "Quatf size mismatch");
static_assert(sizeof(Vectf) == 0x0C, "Vectf size mismatch");
static_assert(sizeof(Posef) == 0x1C, "Posef size mismatch");
static_assert(offsetof(Posef, Orientation) == 0x00, "Posef::Orientation offset mismatch");
static_assert(offsetof(Posef, Position)    == 0x10, "Posef::Position offset mismatch");
static_assert(sizeof(HandJointsLocation) == 0x28, "HandJointsLocation size mismatch");
static_assert(offsetof(HandJointsLocation, locationFlags) == 0x00, "locationFlags offset mismatch");
static_assert(offsetof(HandJointsLocation, pose)          == 0x08, "pose offset mismatch");
static_assert(offsetof(HandJointsLocation, radius)        == 0x24, "radius offset mismatch");

// Complete HandState / PicoHandTracking::HandState_alg (0xBA0 = 2976 bytes).
// Verified byte-for-byte identical between:
//   - libpico_hand_tracking.client.so DWARF (::HandState)
//   - libpvrtrackingservice_orig.so (PicoHandTracking::HandState_alg)
//   - libHandTracking.so static buffers at 0xA43FC8 (Left) and 0xA44B68 (Right)
struct HandState {
    int16_t            Status;                    // +0x0000: HandStatusBits bitmask
    uint8_t            pad_0002[6];               // +0x0002: padding for 8-byte alignment of RootPose
    HandJointsLocation RootPose;                  // +0x0008: wrist root pose (locationFlags unused/0 in stock)
    HandJointsLocation BonePose[kHandJointCount]; // +0x0030: 26 OpenXR hand joints (0..25)
    int16_t            Pinches;                   // +0x0440: unused by stock libHandTracking (stays 0)
    uint8_t            pad_0442[2];               // +0x0442
    float              PinchStrength[5];          // +0x0444: unused by stock libHandTracking (stays 0)
    float              ClickStrength;             // +0x0458: primary click/pinch strength [0..1]
    Posef              PointerPose;               // +0x045C: interaction ray pose (world space)
    float              HandScale;                 // +0x0478: estimated hand scale factor (~1.0)
    TrackingConfidence HandConfidence;            // +0x047C: 0=LOW, 1=HIGH
    TrackingConfidence FingerConfidence[5];       // +0x0480: unused by stock libHandTracking (stays 0)
    uint8_t            pad_0494[4];               // +0x0494: padding for 8-byte alignment of int64_t
    int64_t            RequestedTimeStamp;        // +0x0498: unused by stock libHandTracking (stays 0)
    int64_t            SampleTimeStamp;           // +0x04A0: input camera frame qtime (ns)
    int64_t            OutputTimeStamp;           // +0x04A8: output timestamp (ns; clock or Sample+15ms)
    int16_t            PoseType;                  // +0x04B0: HandPoseType (0 = normal)
    uint8_t            pad_04b2[2];               // +0x04B2
    SkeletonType       HandType;                  // +0x04B4: 0=HandLeft, 1=HandRight (read by ControllerSlam)
    Posef              RootPoseVel;               // +0x04B8: unused by stock libHandTracking
    Posef              BonePoseVel[kHandJointCount]; // +0x04D4: unused by stock libHandTracking
    Posef              RootPoseAcc;               // +0x07AC: unused by stock libHandTracking
    Posef              BonePoseAcc[kHandJointCount]; // +0x07C8: unused by stock libHandTracking
    int16_t            ClickType;                 // +0x0AA0: HandClickType (-1=null, 0=fist, 1=pinch)
    bool               PinchActionReadyOpenxr[4]; // +0x0AA2: [index, middle, ring, little] pinch ready
    bool               AimActionReadyOpenxr;      // +0x0AA6: OpenXR aim action ready
    bool               GripActionReadyOpenxr;     // +0x0AA7: OpenXR grip action ready
    float              PinchActionValueOpenxr[4]; // +0x0AA8: [index, middle, ring, little] pinch value [0..1]
    float              AimActionValueOpenxr;      // +0x0AB8: OpenXR aim/grasp value
    float              GripAtionValueOpenxr;      // +0x0ABC: (original DWARF typo) OpenXR grip value
    Posef              PinchPoseOpenxr[4];        // +0x0AC0: [4] OpenXR pinch poses (world space)
    Posef              AimPoseOpenxr;             // +0x0B30: OpenXR aim pose (world space)
    Posef              PokePoseOpenxr;            // +0x0B4C: OpenXR poke pose (world space)
    Posef              GripPoseOpenxr;            // +0x0B68: OpenXR grip pose (world space)
    Posef              GripSurfacePoseOpenxr;     // +0x0B84: OpenXR grip surface pose (world space)
};

namespace PicoHandTracking {
using SkeletonType  = ::SkeletonType;
using HandState_alg = ::HandState;
} // namespace PicoHandTracking

static_assert(sizeof(HandState) == 0x0BA0, "HandState size mismatch (expected 2976 bytes)");
static_assert(offsetof(HandState, Status)                 == 0x0000, "Status offset mismatch");
static_assert(offsetof(HandState, RootPose)               == 0x0008, "RootPose offset mismatch");
static_assert(offsetof(HandState, BonePose)               == 0x0030, "BonePose offset mismatch");
static_assert(offsetof(HandState, Pinches)                == 0x0440, "Pinches offset mismatch");
static_assert(offsetof(HandState, PinchStrength)          == 0x0444, "PinchStrength offset mismatch");
static_assert(offsetof(HandState, ClickStrength)          == 0x0458, "ClickStrength offset mismatch");
static_assert(offsetof(HandState, PointerPose)            == 0x045C, "PointerPose offset mismatch");
static_assert(offsetof(HandState, HandScale)              == 0x0478, "HandScale offset mismatch");
static_assert(offsetof(HandState, HandConfidence)         == 0x047C, "HandConfidence offset mismatch");
static_assert(offsetof(HandState, FingerConfidence)       == 0x0480, "FingerConfidence offset mismatch");
static_assert(offsetof(HandState, RequestedTimeStamp)     == 0x0498, "RequestedTimeStamp offset mismatch");
static_assert(offsetof(HandState, SampleTimeStamp)        == 0x04A0, "SampleTimeStamp offset mismatch");
static_assert(offsetof(HandState, OutputTimeStamp)        == 0x04A8, "OutputTimeStamp offset mismatch");
static_assert(offsetof(HandState, PoseType)               == 0x04B0, "PoseType offset mismatch");
static_assert(offsetof(HandState, HandType)               == 0x04B4, "HandType offset mismatch");
static_assert(offsetof(HandState, RootPoseVel)            == 0x04B8, "RootPoseVel offset mismatch");
static_assert(offsetof(HandState, BonePoseVel)            == 0x04D4, "BonePoseVel offset mismatch");
static_assert(offsetof(HandState, RootPoseAcc)            == 0x07AC, "RootPoseAcc offset mismatch");
static_assert(offsetof(HandState, BonePoseAcc)            == 0x07C8, "BonePoseAcc offset mismatch");
static_assert(offsetof(HandState, ClickType)              == 0x0AA0, "ClickType offset mismatch");
static_assert(offsetof(HandState, PinchActionReadyOpenxr) == 0x0AA2, "PinchActionReadyOpenxr offset mismatch");
static_assert(offsetof(HandState, AimActionReadyOpenxr)   == 0x0AA6, "AimActionReadyOpenxr offset mismatch");
static_assert(offsetof(HandState, GripActionReadyOpenxr)  == 0x0AA7, "GripActionReadyOpenxr offset mismatch");
static_assert(offsetof(HandState, PinchActionValueOpenxr) == 0x0AA8, "PinchActionValueOpenxr offset mismatch");
static_assert(offsetof(HandState, AimActionValueOpenxr)   == 0x0AB8, "AimActionValueOpenxr offset mismatch");
static_assert(offsetof(HandState, GripAtionValueOpenxr)   == 0x0ABC, "GripAtionValueOpenxr offset mismatch");
static_assert(offsetof(HandState, PinchPoseOpenxr)        == 0x0AC0, "PinchPoseOpenxr offset mismatch");
static_assert(offsetof(HandState, AimPoseOpenxr)          == 0x0B30, "AimPoseOpenxr offset mismatch");
static_assert(offsetof(HandState, PokePoseOpenxr)         == 0x0B4C, "PokePoseOpenxr offset mismatch");
static_assert(offsetof(HandState, GripPoseOpenxr)         == 0x0B68, "GripPoseOpenxr offset mismatch");
static_assert(offsetof(HandState, GripSurfacePoseOpenxr)  == 0x0B84, "GripSurfacePoseOpenxr offset mismatch");

// ============================================================================
// 4. Exported C/C++ Entry Points of libHandTracking.so
// ============================================================================
//
// Resolved via dlsym() in pvr::AlgorithmManager::startAlgorithm (0xb70a0):
//   1. initializeHandTrackingProcess
//   2. shutdownHandTrackingProcess
//   3. inputImageForHandTrackingProcess
//   4. handStateCallbackRegister
//   5. setParam
// Also exported (not dlsym'd by libpvrtrackingservice_orig.so, mirrored in client .so):
//   6. getHandStateNewAxis
//
// IMPORTANT ABI NOTE:
//   inputImageForHandTrackingProcess and setParam take C++ std::vector / std::string
//   by reference across an extern "C" boundary. Both libpvrtrackingservice_orig.so and
//   libHandTracking.so use Android NDK libc++ (24-byte vector, 24-byte SSO string).
//   Any replacement libHandTracking.so MUST be compiled with Android NDK libc++.

using HandStateCallback = void (*)(SkeletonType& hand_type, HandState& hand_state);

extern "C" {

// Initializes the hand tracking pipeline, loads camera calibration and models.
// Returns 0 on success.
int initializeHandTrackingProcess(void);

// Stops pipeline threads and releases resources.
// Returns 0 on success.
int shutdownHandTrackingProcess(void);

// Feeds a synchronized 4-camera frame bundle and bracketing SLAM head poses.
// Caller passes 5 arguments: (frames, prev_pose, next_pose, pose_offset, zero_flag).
// Stock libHandTracking.so only inspects the first 3 arguments (x0, x1, x2).
// Returns 0 on success.
int inputImageForHandTrackingProcess(
    std::vector<pvr::alg_frame_item_t>& frames,
    algo_result_t& prev_pose,
    algo_result_t& next_pose,
    six_dof_t& pose_offset,
    int64_t& unused_flag);

// Registers the callback invoked per hand (HandLeft=0, HandRight=1) upon frame completion.
// Returns true (1) on success.
bool handStateCallbackRegister(HandStateCallback callback);

// Sets a runtime parameter by name.
// Known key from AlgorithmManager::setHighFreqHtState:
//   key = "high_frequency", value = int* (0 = 30 Hz, 1 = 60 Hz)
// Returns 0 on success.
int setParam(const std::string& key, void* value);

// Transforms poses in hand_state by (origin_offset * pose_offset).
// When using_origin_offset != 0, pose_offset is rotated in-place by +90 deg around Z:
//   (x, y) -> (-y, x), (rx, ry) -> (-ry, rx) before building the transform matrix.
// Returns 0 on success.
int getHandStateNewAxis(
    SkeletonType* skeleton_type,
    HandState* hand_state,
    six_dof_t* pose_offset,
    int using_origin_offset,
    six_dof_t* origin_offset);

} // extern "C"

#if defined(_LIBCPP_VERSION) && (defined(__LP64__) || defined(__aarch64__))
static_assert(sizeof(std::string) == 24, "Expected 24-byte libc++ SSO std::string");
static_assert(sizeof(std::vector<pvr::alg_frame_item_t>) == 24, "Expected 24-byte libc++ std::vector");
#endif

// ============================================================================
// 5. Tianti Shared Memory ABI ("HandDetectToSlam")
// ============================================================================
//
// Shared intra-process between libHandTracking.so (writer) and
// libExposureImageProcess.so::HandExposurePredict (reader) via libtianti_shm_dynamic.so.

namespace waterdrop {

class NamedSharedMemoryBase;

// Exact DWARF layout from libtianti_shm_dynamic.so (0x48 = 72 bytes).
struct NamedSharedMemoryParams {
    std::string name;                           // +0x00 (24 B): "HandDetectToSlam"
    bool        is_owner;                       // +0x18: writer=true, reader=false
    uint8_t     pad_19[7];                      // +0x19
    size_t      memory_size;                    // +0x20: 2048
    uint64_t    timeout_secs_to_reconstruct;    // +0x28: 10
    uint64_t    timeout_ms_to_lock;             // +0x30: 5
    uint64_t    max_timeout_cnt_to_reconstruct; // +0x38: 10
    bool        ipc_shared;                     // +0x40: false (intra-process inside pvrtrackingservice)
    uint8_t     pad_41[7];                      // +0x41
};

// Exact DWARF layout & exported symbols from libtianti_shm_dynamic.so (0x68 = 104 bytes).
// Exported mangled names:
//   _ZN9waterdrop23NamedSharedMemoryHolderC1ERKNS_23NamedSharedMemoryParamsE
//   _ZN9waterdrop23NamedSharedMemoryHolderD2Ev / D0Ev  (NOTE: D1Ev is NOT exported!)
//   _ZN9waterdrop23NamedSharedMemoryHolder4InitEv
//   _ZN9waterdrop23NamedSharedMemoryHolder13TryLockMemoryEi
//   _ZN9waterdrop23NamedSharedMemoryHolder9GetMemoryEPPv
//   _ZN9waterdrop23NamedSharedMemoryHolder12UnLockMemoryEv
//
// LINKING REQUIREMENT:
//   Because libtianti_shm_dynamic.so does not export the complete-object destructor (D1Ev),
//   always heap-allocate NamedSharedMemoryHolder (e.g., std::make_unique / std::make_shared /
//   new + delete) so destruction dispatches through the virtual deleting destructor (D0Ev).
//   TryLockMemory(timeout_ms) lazily calls Init() if not yet initialized.
class NamedSharedMemoryHolder {
public:
    explicit NamedSharedMemoryHolder(const NamedSharedMemoryParams& params);
    virtual ~NamedSharedMemoryHolder();

    bool TryLockMemory(int timeout_ms);
    bool LockMemory(); // Declared in DWARF; not exported in libtianti_shm_dynamic.so (use TryLockMemory)
    bool GetMemory(void** out_ptr);
    void UnLockMemory();
    bool Init();
    bool IntraProcessShmInitInternal();
    bool InterProcessShmInitInternal();

private:
    std::shared_ptr<NamedSharedMemoryBase> memory_; // +0x08 (16 B)
    NamedSharedMemoryParams                params_; // +0x18 (72 B)
    bool                                   inited_; // +0x60 (1 B + 7 B tail pad)
};

} // namespace waterdrop

#if defined(_LIBCPP_VERSION) && (defined(__LP64__) || defined(__aarch64__))
static_assert(sizeof(waterdrop::NamedSharedMemoryParams) == 0x48, "NamedSharedMemoryParams size mismatch");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, name)                           == 0x00, "name offset");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, is_owner)                       == 0x18, "is_owner offset");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, memory_size)                    == 0x20, "memory_size offset");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, timeout_secs_to_reconstruct)    == 0x28, "timeout_secs offset");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, timeout_ms_to_lock)             == 0x30, "timeout_ms offset");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, max_timeout_cnt_to_reconstruct) == 0x38, "max_timeout_cnt offset");
static_assert(offsetof(waterdrop::NamedSharedMemoryParams, ipc_shared)                     == 0x40, "ipc_shared offset");
static_assert(sizeof(waterdrop::NamedSharedMemoryHolder) == 0x68, "NamedSharedMemoryHolder size mismatch");
#endif

namespace pico_hand_shm {

inline constexpr const char* kShmName                   = "HandDetectToSlam";
inline constexpr size_t      kShmAllocSizeBytes         = 2048;
inline constexpr uint64_t    kShmTimeoutSecsReconstruct = 10;
inline constexpr uint64_t    kShmTimeoutMsLock          = 5;
inline constexpr uint64_t    kShmMaxTimeoutCnt          = 10;
inline constexpr bool        kShmIpcShared              = false;

inline constexpr int kNumCameras   = 4;
inline constexpr int kNumHands     = 2;  // 0 = Left, 1 = Right
inline constexpr int kNumKeypoints = 21; // 21-point hand landmark topology

// Binary payload written into the first 1088 bytes of "HandDetectToSlam".
// Verified symmetrically in libHandTracking.so (sub_256424) and
// libExposureImageProcess.so (HandExposurePredict).
//
// Encoding rules:
//   - bboxes[cam][hand]:
//       [0] = x1 (px), [1] = y1 (px), [2] = x2 (px), [3] = y2 (px),
//       [4] = score * 100 (int16; zeroed to 0 if score < 0.25 or hand undetected)
//   - keypoints[cam][hand][kp]:
//       [0] = x (px), [1] = y (px),
//       [2] = score * 100 (int16; zeroed to 0 if occluded / invalid / out of view)
struct HandDetectToSlamPayload {
    int16_t bboxes[kNumCameras][kNumHands][5];                // +0x000 (80 B)
    int16_t keypoints[kNumCameras][kNumHands][kNumKeypoints][3]; // +0x050 (1008 B)
};

static_assert(sizeof(HandDetectToSlamPayload) == 1088, "HandDetectToSlamPayload must be 1088 bytes");
static_assert(offsetof(HandDetectToSlamPayload, bboxes)    == 0x000, "bboxes offset mismatch");
static_assert(offsetof(HandDetectToSlamPayload, keypoints) == 0x050, "keypoints offset mismatch");

} // namespace pico_hand_shm
