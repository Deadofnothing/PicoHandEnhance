#include "mm_layer.h"
#include "openxr_min.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

static_assert(XR_ERROR_FEATURE_UNSUPPORTED == -8, "XR_ERROR_FEATURE_UNSUPPORTED must match Khronos -8");

namespace {

int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

// ============================================================================
// Mock PICO OpenXR Runtime
// ============================================================================
struct MockRuntime {
    uint64_t mark_mask = 0;
    int      set_app_ht_calls = 0;
    int      set_app_ht_true_calls = 0;
    int      set_app_ht_false_calls = 0;
    XrBool32 last_app_ht_val = XR_FALSE;
    int32_t  active_input_type = 1; // 1 = controller, 2 = hand
    bool     pico_ext_enabled = false;
    bool     saw_unknown_sysprop_struct = false;
    XrVector3f ctrl_pos[2] = {{0.0f, 0.0f, 0.0f}, {0.5f, 0.0f, 0.0f}};
    XrFlags64  ctrl_flags[2] = {
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT,
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT,
    };
    XrVector3f hand_palm_pos[2] = {{0.02f, 0.0f, 0.0f}, {0.10f, 0.0f, 0.0f}};
    bool     emit_focus_event = false;

    std::unordered_map<XrPath, std::string> paths;
    XrSpace  left_ctrl_space = 0;
    XrSpace  right_ctrl_space = 0;
    XrHandTrackerEXT left_ht = 0;
    XrHandTrackerEXT right_ht = 0;
    uint64_t next_handle = 0x1000;
} M;

void reset_mock() {
    M = MockRuntime{};
    M.paths[1] = "/interaction_profiles/bytedance/pico4_controller";
    M.paths[2] = "/user/hand/left/input/grip/pose";
    M.paths[3] = "/user/hand/right/input/grip/pose";
    M.paths[4] = "/user/hand/left";
    M.paths[5] = "/user/hand/right";
}

XRAPI_ATTR XRAPI_ATTR XrResult XRAPI_CALL mock_xrMarkApiClass(uint64_t mask) {
    M.mark_mask |= mask;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrEnumerateInstanceExtensionProperties(
    const char* layerName, uint32_t cap, uint32_t* countOut, XrExtensionProperties* props) {
    (void)layerName;
    static const char* kBase[] = {
        "XR_EXT_hand_tracking",
        "XR_FB_hand_tracking_aim",
        "XR_EXT_hand_interaction",
    };
    const uint32_t n = 3;
    *countOut = n;
    if (cap == 0) return XR_SUCCESS;
    if (cap < n) return XR_ERROR_SIZE_INSUFFICIENT;
    for (uint32_t i = 0; i < n; ++i) {
        std::memset(props[i].extensionName, 0, XR_MAX_EXTENSION_NAME_SIZE);
        std::strncpy(props[i].extensionName, kBase[i], XR_MAX_EXTENSION_NAME_SIZE - 1);
        props[i].type = XR_TYPE_EXTENSION_PROPERTIES;
        props[i].extensionVersion = 1;
    }
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrCreateInstance(const XrInstanceCreateInfo* ci, XrInstance* out) {
    M.pico_ext_enabled = false;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; ++i) {
        const char* e = ci->enabledExtensionNames[i];
        if (std::strcmp(e, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME) == 0) {
            return XR_ERROR_EXTENSION_NOT_PRESENT; // Real PICO runtime rejects this!
        }
        if (std::strcmp(e, XR_PICO_ANDROID_CONTROLLER_FUNCTION_EXT_ENABLE_NAME) == 0) {
            if ((M.mark_mask & 0x08ULL) == 0) {
                return XR_ERROR_EXTENSION_NOT_PRESENT;
            }
            M.pico_ext_enabled = true;
        }
    }
    *out = ++M.next_handle;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrDestroyInstance(XrInstance) { return XR_SUCCESS; }

XRAPI_ATTR XrResult XRAPI_CALL mock_xrGetSystemProperties(XrInstance, XrSystemId, XrSystemProperties* props) {
    for (auto* p = reinterpret_cast<XrBaseOutStructure*>(props->next); p; p = p->next) {
        if (p->type == XR_TYPE_SYSTEM_SIMULTANEOUS_HANDS_AND_CONTROLLERS_PROPERTIES_META) {
            M.saw_unknown_sysprop_struct = true;
        }
    }
    props->vendorId = 42;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrCreateSession(XrInstance, const void*, XrSession* out) {
    *out = ++M.next_handle;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrDestroySession(XrSession) { return XR_SUCCESS; }

XRAPI_ATTR XrResult XRAPI_CALL mock_xrPollEvent(XrInstance, XrEventDataBuffer* buf) {
    if (M.emit_focus_event) {
        M.emit_focus_event = false;
        auto* ev = reinterpret_cast<XrEventDataSessionStateChanged*>(buf);
        ev->type = XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
        ev->state = XR_SESSION_STATE_FOCUSED;
        ev->session = M.next_handle; // caller sets M.next_handle or uses last session
        return XR_SUCCESS;
    }
    return XR_EVENT_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrPathToString(XrInstance, XrPath path, uint32_t cap, uint32_t* out, char* buf) {
    auto it = M.paths.find(path);
    if (it == M.paths.end()) return XR_ERROR_VALIDATION_FAILURE;
    const uint32_t need = static_cast<uint32_t>(it->second.size() + 1);
    *out = need;
    if (cap == 0) return XR_SUCCESS;
    if (cap < need) return XR_ERROR_SIZE_INSUFFICIENT;
    std::memcpy(buf, it->second.c_str(), need);
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrSuggestBindings(XrInstance, const XrInteractionProfileSuggestedBinding*) {
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrCreateActionSpace(XrSession, const XrActionSpaceCreateInfo* ci, XrSpace* out) {
    *out = ++M.next_handle;
    if (ci->subactionPath == 4) M.left_ctrl_space = *out;
    if (ci->subactionPath == 5) M.right_ctrl_space = *out;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrDestroySpace(XrSpace) { return XR_SUCCESS; }

XRAPI_ATTR XrResult XRAPI_CALL mock_xrLocateSpace(XrSpace space, XrSpace, XrTime, XrSpaceLocation* loc) {
    int side = (space == M.left_ctrl_space) ? 0 : (space == M.right_ctrl_space) ? 1 : -1;
    if (side < 0) {
        loc->locationFlags = 0;
        return XR_SUCCESS;
    }
    loc->locationFlags = M.ctrl_flags[side];
    loc->pose.position = M.ctrl_pos[side];
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrCreateHandTrackerEXT(XrSession, const XrHandTrackerCreateInfoEXT* ci, XrHandTrackerEXT* out) {
    *out = ++M.next_handle;
    if (ci->hand == XR_HAND_LEFT_EXT) M.left_ht = *out;
    if (ci->hand == XR_HAND_RIGHT_EXT) M.right_ht = *out;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrDestroyHandTrackerEXT(XrHandTrackerEXT) { return XR_SUCCESS; }

XRAPI_ATTR XrResult XRAPI_CALL mock_xrLocateHandJointsEXT(XrHandTrackerEXT ht, const XrHandJointsLocateInfoEXT*, XrHandJointLocationsEXT* locs) {
    int side = (ht == M.left_ht) ? 0 : 1;
    locs->isActive = XR_TRUE;
    for (uint32_t i = 0; i < locs->jointCount; ++i) {
        locs->jointLocations[i].locationFlags =
            XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        locs->jointLocations[i].pose.position = M.hand_palm_pos[side];
    }
    for (auto* p = reinterpret_cast<XrBaseOutStructure*>(locs->next); p; p = p->next) {
        if (p->type == XR_TYPE_HAND_TRACKING_AIM_STATE_FB) {
            auto* aim = reinterpret_cast<XrHandTrackingAimStateFB*>(p);
            aim->status = 0x3;
            aim->pinchStrengthIndex = 0.8f;
        }
    }
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrSetAppHandTrackingEnabledPico(XrInstance, XrBool32 enabled) {
    ++M.set_app_ht_calls;
    if (enabled) ++M.set_app_ht_true_calls;
    else ++M.set_app_ht_false_calls;
    M.last_app_ht_val = enabled;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_xrGetActiveInputDeviceTypePico(XrInstance, int32_t* activeType) {
    *activeType = M.active_input_type;
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mock_gipa(XrInstance inst, const char* name, PFN_xrVoidFunction* fn) {
    *fn = nullptr;
    if (std::strcmp(name, "xrEnumerateInstanceExtensionProperties") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrEnumerateInstanceExtensionProperties); return XR_SUCCESS; }
    if (std::strcmp(name, "xrCreateInstance") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrCreateInstance); return XR_SUCCESS; }
    if (std::strcmp(name, "xrMarkApiClass") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrMarkApiClass); return XR_SUCCESS; }
    if (inst == XR_NULL_HANDLE) return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (std::strcmp(name, "xrDestroyInstance") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrDestroyInstance); return XR_SUCCESS; }
    if (std::strcmp(name, "xrGetSystemProperties") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrGetSystemProperties); return XR_SUCCESS; }
    if (std::strcmp(name, "xrCreateSession") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrCreateSession); return XR_SUCCESS; }
    if (std::strcmp(name, "xrDestroySession") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrDestroySession); return XR_SUCCESS; }
    if (std::strcmp(name, "xrPollEvent") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrPollEvent); return XR_SUCCESS; }
    if (std::strcmp(name, "xrPathToString") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrPathToString); return XR_SUCCESS; }
    if (std::strcmp(name, "xrSuggestInteractionProfileBindings") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrSuggestBindings); return XR_SUCCESS; }
    if (std::strcmp(name, "xrCreateActionSpace") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrCreateActionSpace); return XR_SUCCESS; }
    if (std::strcmp(name, "xrDestroySpace") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrDestroySpace); return XR_SUCCESS; }
    if (std::strcmp(name, "xrLocateSpace") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrLocateSpace); return XR_SUCCESS; }
    if (std::strcmp(name, "xrCreateHandTrackerEXT") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrCreateHandTrackerEXT); return XR_SUCCESS; }
    if (std::strcmp(name, "xrDestroyHandTrackerEXT") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrDestroyHandTrackerEXT); return XR_SUCCESS; }
    if (std::strcmp(name, "xrLocateHandJointsEXT") == 0) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrLocateHandJointsEXT); return XR_SUCCESS; }
    if (std::strcmp(name, "xrSetAppHandTrackingEnabledPico") == 0 && M.pico_ext_enabled) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrSetAppHandTrackingEnabledPico); return XR_SUCCESS; }
    if (std::strcmp(name, "xrGetActiveInputDeviceTypePico") == 0 && M.pico_ext_enabled) { *fn = reinterpret_cast<PFN_xrVoidFunction>(&mock_xrGetActiveInputDeviceTypePico); return XR_SUCCESS; }
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

template <typename Fn>
Fn get_proc(XrInstance inst, const char* name) {
    PFN_xrVoidFunction fn = nullptr;
    if (pico_mm_xr::mm_xrGetInstanceProcAddr(inst, name, &fn) != XR_SUCCESS) return nullptr;
    return reinterpret_cast<Fn>(fn);
}

void test_extension_enum_and_gating() {
    reset_mock();
    pico_mm_xr::reset_layer_state_for_test();
    pico_mm_xr::set_real_gipa(&mock_gipa);

    // 1. xrGetInstanceProcAddr("xrGetInstanceProcAddr") must return wrapper itself!
    auto self_gipa = get_proc<PFN_xrGetInstanceProcAddr>(XR_NULL_HANDLE, "xrGetInstanceProcAddr");
    CHECK(self_gipa == &pico_mm_xr::mm_xrGetInstanceProcAddr);

    // 2. Enumerate extensions advertises XR_META_simultaneous_hands_and_controllers v1
    auto pfn_enum = get_proc<PFN_xrEnumerateInstanceExtensionProperties>(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties");
    CHECK(pfn_enum != nullptr);
    uint32_t count = 0;
    CHECK(pfn_enum(nullptr, 0, &count, nullptr) == XR_SUCCESS);
    CHECK(count == 4);

    // Insufficient buffer returns XR_ERROR_SIZE_INSUFFICIENT
    std::vector<XrExtensionProperties> small(3);
    CHECK(pfn_enum(nullptr, 3, &count, small.data()) == XR_ERROR_SIZE_INSUFFICIENT);
    CHECK(count == 4);

    std::vector<XrExtensionProperties> exts(4);
    for (auto& e : exts) e.type = XR_TYPE_EXTENSION_PROPERTIES;
    CHECK(pfn_enum(nullptr, 4, &count, exts.data()) == XR_SUCCESS);
    bool found_mm = false;
    for (const auto& e : exts) {
        if (std::strcmp(e.extensionName, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME) == 0 &&
            e.extensionVersion == 1) {
            found_mm = true;
        }
    }
    CHECK(found_mm);

    // 3. Instance WITHOUT extension enabled must reject xrResume/Pause lookup & never call xrMarkApiClass
    auto pfn_create = get_proc<PFN_xrCreateInstance>(XR_NULL_HANDLE, "xrCreateInstance");
    const char* plain_exts[] = {"XR_EXT_hand_tracking"};
    XrInstanceCreateInfo ci{};
    ci.type = XR_TYPE_INSTANCE_CREATE_INFO;
    ci.enabledExtensionCount = 1;
    ci.enabledExtensionNames = plain_exts;
    XrInstance inst_plain = XR_NULL_HANDLE;
    CHECK(pfn_create(&ci, &inst_plain) == XR_SUCCESS);
    CHECK(M.mark_mask == 0);
    PFN_xrVoidFunction fn = nullptr;
    CHECK(pico_mm_xr::mm_xrGetInstanceProcAddr(inst_plain, "xrResumeSimultaneousHandsAndControllersTrackingMETA", &fn) == XR_ERROR_FUNCTION_UNSUPPORTED);
    CHECK(fn == nullptr);
    auto pfn_destroy = get_proc<PFN_xrDestroyInstance>(inst_plain, "xrDestroyInstance");
    CHECK(pfn_destroy(inst_plain) == XR_SUCCESS);
}

void test_multimodal_lifecycle_and_suppression() {
    reset_mock();
    pico_mm_xr::reset_layer_state_for_test();
    pico_mm_xr::set_real_gipa(&mock_gipa);
    pico_mm_xr::TestConfigOverrides ov;
    ov.active = true;
    ov.suppress_held = true;
    ov.suppress_on_m = 0.13f;
    ov.suppress_off_m = 0.16f;
    pico_mm_xr::set_test_config_overrides(ov);

    auto pfn_create = get_proc<PFN_xrCreateInstance>(XR_NULL_HANDLE, "xrCreateInstance");
    const char* mm_exts[] = {
        "XR_EXT_hand_tracking",
        XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME,
    };
    XrInstanceCreateInfo ci{};
    ci.type = XR_TYPE_INSTANCE_CREATE_INFO;
    ci.enabledExtensionCount = 2;
    ci.enabledExtensionNames = mm_exts;
    XrInstance inst = XR_NULL_HANDLE;
    CHECK(pfn_create(&ci, &inst) == XR_SUCCESS);
    CHECK((M.mark_mask & 0x08ULL) != 0);
    CHECK(M.pico_ext_enabled);

    // System properties: unlink/relink and report supportsSimultaneousHandsAndControllers == XR_TRUE
    auto pfn_gsp = get_proc<PFN_xrGetSystemProperties>(inst, "xrGetSystemProperties");
    XrSystemSimultaneousHandsAndControllersPropertiesMETA mm_prop{};
    mm_prop.type = XR_TYPE_SYSTEM_SIMULTANEOUS_HANDS_AND_CONTROLLERS_PROPERTIES_META;
    mm_prop.supportsSimultaneousHandsAndControllers = XR_FALSE;
    XrSystemProperties sys_props{};
    sys_props.type = XR_TYPE_SYSTEM_PROPERTIES;
    sys_props.next = &mm_prop;
    CHECK(pfn_gsp(inst, 1, &sys_props) == XR_SUCCESS);
    CHECK(!M.saw_unknown_sysprop_struct);
    CHECK(sys_props.next == &mm_prop);
    CHECK(sys_props.vendorId == 42);
    CHECK(mm_prop.supportsSimultaneousHandsAndControllers == XR_TRUE);

    // Session + Resume / Pause validation & idempotency
    auto pfn_cs = get_proc<PFN_xrCreateSession>(inst, "xrCreateSession");
    auto pfn_ds = get_proc<PFN_xrDestroySession>(inst, "xrDestroySession");
    auto pfn_res = get_proc<PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA>(inst, "xrResumeSimultaneousHandsAndControllersTrackingMETA");
    auto pfn_pau = get_proc<PFN_xrPauseSimultaneousHandsAndControllersTrackingMETA>(inst, "xrPauseSimultaneousHandsAndControllersTrackingMETA");
    CHECK(pfn_res != nullptr && pfn_pau != nullptr);

    XrSession sess = XR_NULL_HANDLE;
    CHECK(pfn_cs(inst, nullptr, &sess) == XR_SUCCESS);

    // Bad struct type rejected
    XrSimultaneousHandsAndControllersTrackingResumeInfoMETA bad_ri{999, nullptr};
    CHECK(pfn_res(sess, &bad_ri) == XR_ERROR_VALIDATION_FAILURE);

    // Valid resume triggers SetAppHandTrackingEnabled(TRUE)
    XrSimultaneousHandsAndControllersTrackingResumeInfoMETA ri{
        XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_RESUME_INFO_META, nullptr};
    CHECK(pfn_res(sess, &ri) == XR_SUCCESS);
    CHECK(M.set_app_ht_true_calls == 1);

    // Idempotent second resume returns XR_SUCCESS without redundant IPC
    CHECK(pfn_res(sess, &ri) == XR_SUCCESS);
    CHECK(M.set_app_ht_true_calls == 1);

    // Bind controller grip spaces + hand trackers
    auto pfn_sug = get_proc<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings");
    auto pfn_cas = get_proc<PFN_xrCreateActionSpace>(inst, "xrCreateActionSpace");
    auto pfn_cht = get_proc<PFN_xrCreateHandTrackerEXT>(inst, "xrCreateHandTrackerEXT");
    auto pfn_lht = get_proc<PFN_xrLocateHandJointsEXT>(inst, "xrLocateHandJointsEXT");

    XrActionSuggestedBinding bindings[2] = {{100, 2}, {101, 3}};
    XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, 1, 2, bindings};
    CHECK(pfn_sug(inst, &sb) == XR_SUCCESS);

    XrActionSpaceCreateInfo asci_l{XR_TYPE_ACTION_SPACE_CREATE_INFO, nullptr, 100, 4, {}};
    XrActionSpaceCreateInfo asci_r{XR_TYPE_ACTION_SPACE_CREATE_INFO, nullptr, 101, 5, {}};
    XrSpace sp_l = 0, sp_r = 0;
    CHECK(pfn_cas(sess, &asci_l, &sp_l) == XR_SUCCESS);
    CHECK(pfn_cas(sess, &asci_r, &sp_r) == XR_SUCCESS);

    XrHandTrackerCreateInfoEXT htci_l{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT, nullptr, XR_HAND_LEFT_EXT, 0};
    XrHandTrackerCreateInfoEXT htci_r{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT, nullptr, XR_HAND_RIGHT_EXT, 0};
    XrHandTrackerEXT ht_l = 0, ht_r = 0;
    CHECK(pfn_cht(sess, &htci_l, &ht_l) == XR_SUCCESS);
    CHECK(pfn_cht(sess, &htci_r, &ht_r) == XR_SUCCESS);

    // Left hand is 2 cm from left controller -> SUPPRESSED (isActive=FALSE, aim=0)
    // Right hand is 40 cm from right controller -> ACTIVE (isActive=TRUE, aim=0x3)
    XrHandJointLocationEXT joints[26]{};
    XrHandTrackingAimStateFB aim{};
    aim.type = XR_TYPE_HAND_TRACKING_AIM_STATE_FB;
    XrHandJointLocationsEXT locs{XR_TYPE_HAND_JOINT_LOCATIONS_EXT, &aim, XR_FALSE, 26, joints};
    XrHandJointsLocateInfoEXT li{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT, nullptr, 1, 1000};

    CHECK(pfn_lht(ht_l, &li, &locs) == XR_SUCCESS);
    CHECK(locs.isActive == XR_FALSE);
    CHECK(joints[0].locationFlags == 0);
    CHECK(aim.status == 0);

    CHECK(pfn_lht(ht_r, &li, &locs) == XR_SUCCESS);
    CHECK(locs.isActive == XR_TRUE);
    CHECK(aim.status == 0x3);

    // Hysteresis test: move left hand to 14.5 cm (between 13 cm on and 16 cm off) -> stays suppressed
    M.hand_palm_pos[0] = {0.145f, 0.0f, 0.0f};
    CHECK(pfn_lht(ht_l, &li, &locs) == XR_SUCCESS);
    CHECK(locs.isActive == XR_FALSE);

    // Move left hand to 18 cm (> 16 cm) -> bare hand released!
    M.hand_palm_pos[0] = {0.18f, 0.0f, 0.0f};
    CHECK(pfn_lht(ht_l, &li, &locs) == XR_SUCCESS);
    CHECK(locs.isActive == XR_TRUE);

    // Pause in primary HAND mode (active_input_type == 2) must NOT stop hand tracking
    M.active_input_type = 2;
    XrSimultaneousHandsAndControllersTrackingPauseInfoMETA pi{
        XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_PAUSE_INFO_META, nullptr};
    CHECK(pfn_pau(sess, &pi) == XR_SUCCESS);
    CHECK(M.set_app_ht_false_calls == 0);

    // Resume again, then Pause in CONTROLLER mode (active_input_type == 1) MUST stop hand tracking
    M.active_input_type = 1;
    CHECK(pfn_res(sess, &ri) == XR_SUCCESS);
    CHECK(M.set_app_ht_true_calls == 2);
    CHECK(pfn_pau(sess, &pi) == XR_SUCCESS);
    CHECK(M.set_app_ht_false_calls == 1);

    // Resume + DestroySession auto-pauses cleanly
    CHECK(pfn_res(sess, &ri) == XR_SUCCESS);
    CHECK(pfn_ds(sess) == XR_SUCCESS);
    CHECK(M.set_app_ht_false_calls == 2);

    auto pfn_di = get_proc<PFN_xrDestroyInstance>(inst, "xrDestroyInstance");
    CHECK(pfn_di(inst) == XR_SUCCESS);
}

} // namespace

int main() {
    test_extension_enum_and_gating();
    test_multimodal_lifecycle_and_suppression();
    if (g_failures == 0) {
        std::printf("ALL mm_layer_test CHECKS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "mm_layer_test FAILED with %d errors\n", g_failures);
    return 1;
}
