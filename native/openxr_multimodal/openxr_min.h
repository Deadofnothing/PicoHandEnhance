#pragma once

#include <cstddef>
#include <cstdint>

// Minimal Khronos OpenXR 1.0/1.1 ABI definitions for PICO 4 Pro (arm64-v8a & armeabi-v7a).
// Matches official openxr.h / openxr_platform.h / openxr_loader_negotiation.h layouts.

#if defined(__ANDROID__) && defined(__arm__)
#ifndef XRAPI_ATTR
#define XRAPI_ATTR __attribute__((pcs("aapcs-vfp")))
#endif
#ifndef XRAPI_CALL
#define XRAPI_CALL
#endif
#ifndef XRAPI_PTR
#define XRAPI_PTR __attribute__((pcs("aapcs-vfp")))
#endif
#else
#ifndef XRAPI_ATTR
#define XRAPI_ATTR
#endif
#ifndef XRAPI_CALL
#define XRAPI_CALL
#endif
#ifndef XRAPI_PTR
#define XRAPI_PTR XRAPI_CALL
#endif
#endif

typedef uint64_t XrVersion;
typedef uint64_t XrFlags64;
typedef uint64_t XrSystemId;
typedef uint32_t XrBool32;
typedef uint64_t XrPath;
typedef int64_t  XrTime;
typedef int32_t  XrResult;
typedef int32_t  XrStructureType;

// On 64-bit OpenXR handles are opaque pointers (8 bytes); on 32-bit OpenXR defines handles as uint64_t (8 bytes).
// Using uint64_t matches ARM64 register passing (x0..x7) AND 32-bit OpenXR ABI (8-byte handle).
typedef uint64_t XrInstance;
typedef uint64_t XrSession;
typedef uint64_t XrSpace;
typedef uint64_t XrActionSet;
typedef uint64_t XrAction;
typedef uint64_t XrHandTrackerEXT;

static_assert(sizeof(XrInstance) == 8, "XrInstance must be 8 bytes");
static_assert(sizeof(XrSession) == 8, "XrSession must be 8 bytes");
static_assert(sizeof(XrSpace) == 8, "XrSpace must be 8 bytes");
static_assert(sizeof(XrActionSet) == 8, "XrActionSet must be 8 bytes");
static_assert(sizeof(XrAction) == 8, "XrAction must be 8 bytes");
static_assert(sizeof(XrHandTrackerEXT) == 8, "XrHandTrackerEXT must be 8 bytes");

constexpr XrBool32   XR_FALSE = 0;
constexpr XrBool32   XR_TRUE  = 1;
constexpr uint64_t   XR_NULL_HANDLE = 0;
constexpr XrPath     XR_NULL_PATH = 0;
constexpr XrSystemId XR_NULL_SYSTEM_ID = 0;

constexpr uint32_t XR_MAX_EXTENSION_NAME_SIZE   = 128;
constexpr uint32_t XR_MAX_APPLICATION_NAME_SIZE = 128;
constexpr uint32_t XR_MAX_ENGINE_NAME_SIZE      = 128;

// Core XrResult values (exact Khronos OpenXR 1.0/1.1 enum values)
constexpr XrResult XR_SUCCESS                      = 0;
constexpr XrResult XR_EVENT_UNAVAILABLE            = 4;
constexpr XrResult XR_ERROR_VALIDATION_FAILURE     = -1;
constexpr XrResult XR_ERROR_RUNTIME_FAILURE        = -2;
constexpr XrResult XR_ERROR_INITIALIZATION_FAILED  = -6;
constexpr XrResult XR_ERROR_FUNCTION_UNSUPPORTED   = -7;
constexpr XrResult XR_ERROR_FEATURE_UNSUPPORTED    = -8;
constexpr XrResult XR_ERROR_EXTENSION_NOT_PRESENT  = -9;
constexpr XrResult XR_ERROR_SIZE_INSUFFICIENT      = -11;
constexpr XrResult XR_ERROR_HANDLE_INVALID         = -12;

inline constexpr bool XR_SUCCEEDED(XrResult result) { return result >= 0; }

// Core & Extension XrStructureType values
constexpr XrStructureType XR_TYPE_EXTENSION_PROPERTIES                               = 2;
constexpr XrStructureType XR_TYPE_INSTANCE_CREATE_INFO                               = 3;
constexpr XrStructureType XR_TYPE_SYSTEM_PROPERTIES                                  = 5;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED                   = 18;
constexpr XrStructureType XR_TYPE_SPACE_LOCATION                                     = 42;
constexpr XrStructureType XR_TYPE_ACTION_SPACE_CREATE_INFO                           = 38;
constexpr XrStructureType XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING              = 51;
constexpr XrStructureType XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT                = 1000051000;
constexpr XrStructureType XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT                       = 1000051001;
constexpr XrStructureType XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT                        = 1000051002;
constexpr XrStructureType XR_TYPE_HAND_JOINT_LOCATIONS_EXT                           = 1000051003;
constexpr XrStructureType XR_TYPE_HAND_JOINT_VELOCITIES_EXT                          = 1000051004;
constexpr XrStructureType XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR                       = 1000089000;
constexpr XrStructureType XR_TYPE_HAND_TRACKING_AIM_STATE_FB                         = 1000111001;

// XR_META_simultaneous_hands_and_controllers (Extension #533, Spec Version 1)
constexpr const char*     XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME               = "XR_META_simultaneous_hands_and_controllers";
constexpr uint32_t        XR_META_simultaneous_hands_and_controllers_SPEC_VERSION                 = 1;
constexpr XrStructureType XR_TYPE_SYSTEM_SIMULTANEOUS_HANDS_AND_CONTROLLERS_PROPERTIES_META       = 1000532001;
constexpr XrStructureType XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_RESUME_INFO_META    = 1000532002;
constexpr XrStructureType XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_PAUSE_INFO_META     = 1000532003;

// PICO internal extension needed for xrSetAppHandTrackingEnabledPico / xrGetActiveInputDeviceTypePico
constexpr const char* XR_PICO_ANDROID_CONTROLLER_FUNCTION_EXT_ENABLE_NAME = "XR_PICO_android_controller_function_ext_enable";

// XrSessionState
constexpr int32_t XR_SESSION_STATE_FOCUSED = 5;

// XrHandEXT
constexpr int32_t XR_HAND_LEFT_EXT  = 1;
constexpr int32_t XR_HAND_RIGHT_EXT = 2;

// XrHandJointEXT indices
constexpr uint32_t XR_HAND_JOINT_PALM_EXT  = 0;
constexpr uint32_t XR_HAND_JOINT_WRIST_EXT = 1;

// XrSpaceLocationFlags
constexpr XrFlags64 XR_SPACE_LOCATION_ORIENTATION_VALID_BIT   = 0x00000001ULL;
constexpr XrFlags64 XR_SPACE_LOCATION_POSITION_VALID_BIT      = 0x00000002ULL;
constexpr XrFlags64 XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT = 0x00000004ULL;
constexpr XrFlags64 XR_SPACE_LOCATION_POSITION_TRACKED_BIT    = 0x00000008ULL;

typedef void (XRAPI_PTR *PFN_xrVoidFunction)(void);

typedef struct XrBaseInStructure {
    XrStructureType                 type;
    const struct XrBaseInStructure* next;
} XrBaseInStructure;

typedef struct XrBaseOutStructure {
    XrStructureType            type;
    struct XrBaseOutStructure* next;
} XrBaseOutStructure;

typedef struct XrQuaternionf {
    float x;
    float y;
    float z;
    float w;
} XrQuaternionf;

typedef struct XrVector3f {
    float x;
    float y;
    float z;
} XrVector3f;

typedef struct XrPosef {
    XrQuaternionf orientation;
    XrVector3f    position;
} XrPosef;

typedef struct XrExtensionProperties {
    XrStructureType type;
    void*           next;
    char            extensionName[XR_MAX_EXTENSION_NAME_SIZE];
    uint32_t        extensionVersion;
} XrExtensionProperties;

typedef struct XrApplicationInfo {
    char      applicationName[XR_MAX_APPLICATION_NAME_SIZE];
    uint32_t  applicationVersion;
    char      engineName[XR_MAX_ENGINE_NAME_SIZE];
    uint32_t  engineVersion;
    XrVersion apiVersion;
} XrApplicationInfo;

typedef struct XrInstanceCreateInfo {
    XrStructureType          type;
    const void*              next;
    XrFlags64                createFlags;
    XrApplicationInfo        applicationInfo;
    uint32_t                 enabledApiLayerCount;
    const char* const*       enabledApiLayerNames;
    uint32_t                 enabledExtensionCount;
    const char* const*       enabledExtensionNames;
} XrInstanceCreateInfo;

typedef struct XrSystemProperties {
    XrStructureType type;
    void*           next;
    XrSystemId      systemId;
    uint32_t        vendorId;
    char            systemName[256];
    uint32_t        maxSwapchainImageHeight;
    uint32_t        maxSwapchainImageWidth;
    uint32_t        maxLayerCount;
    XrBool32        orientationTracking;
    XrBool32        positionTracking;
} XrSystemProperties;

typedef struct XrSystemSimultaneousHandsAndControllersPropertiesMETA {
    XrStructureType type;
    void*           next;
    XrBool32        supportsSimultaneousHandsAndControllers;
} XrSystemSimultaneousHandsAndControllersPropertiesMETA;

typedef struct XrSimultaneousHandsAndControllersTrackingResumeInfoMETA {
    XrStructureType type;
    const void*     next;
} XrSimultaneousHandsAndControllersTrackingResumeInfoMETA;

typedef struct XrSimultaneousHandsAndControllersTrackingPauseInfoMETA {
    XrStructureType type;
    const void*     next;
} XrSimultaneousHandsAndControllersTrackingPauseInfoMETA;

typedef struct XrEventDataBuffer {
    XrStructureType type;
    const void*     next;
    uint8_t         varying[4000];
} XrEventDataBuffer;

typedef struct XrEventDataSessionStateChanged {
    XrStructureType type;
    const void*     next;
    XrSession       session;
    int32_t         state;
    XrTime          time;
} XrEventDataSessionStateChanged;

typedef struct XrHandTrackerCreateInfoEXT {
    XrStructureType type;
    const void*     next;
    int32_t         hand;
    int32_t         handJointSet;
} XrHandTrackerCreateInfoEXT;

typedef struct XrHandJointsLocateInfoEXT {
    XrStructureType type;
    const void*     next;
    XrSpace         baseSpace;
    XrTime          time;
} XrHandJointsLocateInfoEXT;

typedef struct XrHandJointLocationEXT {
    XrFlags64 locationFlags;
    XrPosef   pose;
    float     radius;
} XrHandJointLocationEXT;
static_assert(sizeof(XrHandJointLocationEXT) == 40, "XrHandJointLocationEXT must be 40 bytes");

typedef struct XrHandJointLocationsEXT {
    XrStructureType         type;
    void*                   next;
    XrBool32                isActive;
    uint32_t                jointCount;
    XrHandJointLocationEXT* jointLocations;
} XrHandJointLocationsEXT;

typedef struct XrHandTrackingAimStateFB {
    XrStructureType type;
    void*           next;
    XrFlags64       status;
    XrPosef         aimPose;
    float           pinchStrengthIndex;
    float           pinchStrengthMiddle;
    float           pinchStrengthRing;
    float           pinchStrengthLittle;
} XrHandTrackingAimStateFB;

typedef struct XrHandJointVelocityEXT {
    XrFlags64  velocityFlags;
    XrVector3f linearVelocity;
    XrVector3f angularVelocity;
} XrHandJointVelocityEXT;

typedef struct XrHandJointVelocitiesEXT {
    XrStructureType         type;
    void*                   next;
    uint32_t                jointCount;
    XrHandJointVelocityEXT* jointVelocities;
} XrHandJointVelocitiesEXT;

typedef struct XrSpaceLocation {
    XrStructureType type;
    void*           next;
    XrFlags64       locationFlags;
    XrPosef         pose;
} XrSpaceLocation;

typedef struct XrActionSuggestedBinding {
    XrAction action;
    XrPath   binding;
} XrActionSuggestedBinding;

typedef struct XrInteractionProfileSuggestedBinding {
    XrStructureType                 type;
    const void*                     next;
    XrPath                          interactionProfile;
    uint32_t                        countSuggestedBindings;
    const XrActionSuggestedBinding* suggestedBindings;
} XrInteractionProfileSuggestedBinding;

typedef struct XrActionSpaceCreateInfo {
    XrStructureType type;
    const void*     next;
    XrAction        action;
    XrPath          subactionPath;
    XrPosef         poseInActionSpace;
} XrActionSpaceCreateInfo;

typedef struct XrLoaderInitInfoBaseHeaderKHR {
    XrStructureType type;
    const void*     next;
} XrLoaderInitInfoBaseHeaderKHR;

typedef struct XrLoaderInitInfoAndroidKHR {
    XrStructureType type;
    const void*     next;
    void*           applicationVM;
    void*           applicationContext;
} XrLoaderInitInfoAndroidKHR;

// OpenXR Loader Negotiation structs (openxr_loader_negotiation.h)
typedef XrResult (XRAPI_PTR *PFN_xrGetInstanceProcAddr)(XrInstance instance, const char* name, PFN_xrVoidFunction* function);

typedef struct XrNegotiateLoaderInfo {
    uint32_t  structType;
    uint32_t  structVersion;
    size_t    structSize;
    uint32_t  minInterfaceVersion;
    uint32_t  maxInterfaceVersion;
    XrVersion minApiVersion;
    XrVersion maxApiVersion;
} XrNegotiateLoaderInfo;

typedef struct XrNegotiateRuntimeRequest {
    uint32_t                  structType;
    uint32_t                  structVersion;
    size_t                    structSize;
    uint32_t                  runtimeInterfaceVersion;
    XrVersion                 runtimeApiVersion;
    PFN_xrGetInstanceProcAddr getInstanceProcAddr;
} XrNegotiateRuntimeRequest;

// Function pointer typedefs
typedef XrResult (XRAPI_PTR *PFN_xrInitializeLoaderKHR)(const XrLoaderInitInfoBaseHeaderKHR* loaderInitInfo);
typedef XrResult (XRAPI_PTR *PFN_xrNegotiateLoaderRuntimeInterface)(const XrNegotiateLoaderInfo* loaderInfo, XrNegotiateRuntimeRequest* runtimeRequest);
typedef XrResult (XRAPI_PTR *PFN_xrEnumerateInstanceExtensionProperties)(const char* layerName, uint32_t propertyCapacityInput, uint32_t* propertyCountOutput, XrExtensionProperties* properties);
typedef XrResult (XRAPI_PTR *PFN_xrCreateInstance)(const XrInstanceCreateInfo* createInfo, XrInstance* instance);
typedef XrResult (XRAPI_PTR *PFN_xrDestroyInstance)(XrInstance instance);
typedef XrResult (XRAPI_PTR *PFN_xrGetSystemProperties)(XrInstance instance, XrSystemId systemId, XrSystemProperties* properties);
typedef XrResult (XRAPI_PTR *PFN_xrCreateSession)(XrInstance instance, const void* createInfo, XrSession* session);
typedef XrResult (XRAPI_PTR *PFN_xrDestroySession)(XrSession session);
typedef XrResult (XRAPI_PTR *PFN_xrPollEvent)(XrInstance instance, XrEventDataBuffer* eventData);
typedef XrResult (XRAPI_PTR *PFN_xrPathToString)(XrInstance instance, XrPath path, uint32_t bufferCapacityInput, uint32_t* bufferCountOutput, char* buffer);
typedef XrResult (XRAPI_PTR *PFN_xrSuggestInteractionProfileBindings)(XrInstance instance, const XrInteractionProfileSuggestedBinding* suggestedBindings);
typedef XrResult (XRAPI_PTR *PFN_xrCreateActionSet)(XrInstance instance, const void* createInfo, XrActionSet* actionSet);
typedef XrResult (XRAPI_PTR *PFN_xrDestroyActionSet)(XrActionSet actionSet);
typedef XrResult (XRAPI_PTR *PFN_xrCreateAction)(XrActionSet actionSet, const void* createInfo, XrAction* action);
typedef XrResult (XRAPI_PTR *PFN_xrDestroyAction)(XrAction action);
typedef XrResult (XRAPI_PTR *PFN_xrCreateReferenceSpace)(XrSession session, const void* createInfo, XrSpace* space);
typedef XrResult (XRAPI_PTR *PFN_xrCreateActionSpace)(XrSession session, const XrActionSpaceCreateInfo* createInfo, XrSpace* space);
typedef XrResult (XRAPI_PTR *PFN_xrDestroySpace)(XrSpace space);
typedef XrResult (XRAPI_PTR *PFN_xrLocateSpace)(XrSpace space, XrSpace baseSpace, XrTime time, XrSpaceLocation* location);
typedef XrResult (XRAPI_PTR *PFN_xrCreateHandTrackerEXT)(XrSession session, const XrHandTrackerCreateInfoEXT* createInfo, XrHandTrackerEXT* handTracker);
typedef XrResult (XRAPI_PTR *PFN_xrDestroyHandTrackerEXT)(XrHandTrackerEXT handTracker);
typedef XrResult (XRAPI_PTR *PFN_xrLocateHandJointsEXT)(XrHandTrackerEXT handTracker, const XrHandJointsLocateInfoEXT* locateInfo, XrHandJointLocationsEXT* locations);

// PICO internal runtime functions
typedef XrResult (XRAPI_PTR *PFN_xrMarkApiClass)(uint64_t mask);
typedef XrResult (XRAPI_PTR *PFN_xrSetAppHandTrackingEnabledPico)(XrInstance instance, XrBool32 enabled);
typedef XrResult (XRAPI_PTR *PFN_xrGetActiveInputDeviceTypePico)(XrInstance instance, int32_t* activeType);

// XR_META_simultaneous_hands_and_controllers functions
typedef XrResult (XRAPI_PTR *PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA)(
    XrSession session,
    const XrSimultaneousHandsAndControllersTrackingResumeInfoMETA* resumeInfo);
typedef XrResult (XRAPI_PTR *PFN_xrPauseSimultaneousHandsAndControllersTrackingMETA)(
    XrSession session,
    const XrSimultaneousHandsAndControllersTrackingPauseInfoMETA* pauseInfo);
