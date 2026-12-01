#include "mm_layer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#include <sys/system_properties.h>
#define MM_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PicoMultimodalXR", __VA_ARGS__)
#define MM_LOGW(...) __android_log_print(ANDROID_LOG_WARN,  "PicoMultimodalXR", __VA_ARGS__)
#define MM_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PicoMultimodalXR", __VA_ARGS__)
#else
#define MM_LOGI(...) do {} while (0)
#define MM_LOGW(...) do {} while (0)
#define MM_LOGE(...) do {} while (0)
#endif

namespace pico_mm_xr {

namespace {

constexpr const char* kPropSuppressHeld   = "persist.pxr.multimodal.suppress_held";
constexpr const char* kPropSuppressCm     = "persist.pxr.multimodal.suppress_cm";
constexpr const char* kPropActiveInputDev = "pvr.active.input_device";

constexpr uint64_t kPicoApiClassOnlyBit = 0x08ULL; // Enables XR_PICO_android_controller_function_ext_enable

struct CtrlActionHint {
    int side = -1;     // 0 = left, 1 = right, 2 = both (disambiguated by subactionPath)
    int priority = 0;  // 2 = grip/pose, 1 = aim/pose
};

struct InstanceState {
    uint64_t   obj_id = 0;
    XrInstance handle = XR_NULL_HANDLE;
    bool       multimodal_enabled = false;
    bool       native_meta_passthrough = false;
    bool       multimodal_supported = false;
    bool       app_requested_pico_ctrl_ext = false;

    PFN_xrDestroyInstance                                      pfn_destroy_instance = nullptr;
    PFN_xrGetSystemProperties                                  pfn_get_system_properties = nullptr;
    PFN_xrCreateSession                                        pfn_create_session = nullptr;
    PFN_xrDestroySession                                       pfn_destroy_session = nullptr;
    PFN_xrPollEvent                                            pfn_poll_event = nullptr;
    PFN_xrPathToString                                         pfn_path_to_string = nullptr;
    PFN_xrSuggestInteractionProfileBindings                    pfn_suggest_bindings = nullptr;
    PFN_xrCreateActionSet                                      pfn_create_action_set = nullptr;
    PFN_xrDestroyActionSet                                     pfn_destroy_action_set = nullptr;
    PFN_xrCreateAction                                         pfn_create_action = nullptr;
    PFN_xrDestroyAction                                        pfn_destroy_action = nullptr;
    PFN_xrCreateReferenceSpace                                 pfn_create_reference_space = nullptr;
    PFN_xrCreateActionSpace                                    pfn_create_action_space = nullptr;
    PFN_xrDestroySpace                                         pfn_destroy_space = nullptr;
    PFN_xrLocateSpace                                          pfn_locate_space = nullptr;
    PFN_xrCreateHandTrackerEXT                                 pfn_create_hand_tracker = nullptr;
    PFN_xrDestroyHandTrackerEXT                                pfn_destroy_hand_tracker = nullptr;
    PFN_xrLocateHandJointsEXT                                  pfn_locate_hand_joints = nullptr;
    PFN_xrSetAppHandTrackingEnabledPico                        pfn_set_app_ht = nullptr;
    PFN_xrGetActiveInputDeviceTypePico                         pfn_get_active_input = nullptr;
    PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA    pfn_native_resume_mm = nullptr;
    PFN_xrPauseSimultaneousHandsAndControllersTrackingMETA     pfn_native_pause_mm = nullptr;

    // Suggested bindings stored per interaction profile so re-suggestion replaces prior bindings cleanly.
    std::unordered_map<XrPath, std::unordered_map<XrAction, CtrlActionHint>> profile_ctrl_actions;
    std::unordered_map<XrAction, CtrlActionHint> ctrl_actions;
};

struct SessionState {
    uint64_t   obj_id = 0;
    XrSession  handle = XR_NULL_HANDLE;
    XrInstance instance = XR_NULL_HANDLE;
    bool       simultaneous_resumed = false;
    bool       retiring = false;
    uint64_t   suppress_gen = 0;
    bool       held_suppressed[2] = {false, false};
    std::vector<XrSpace> ctrl_spaces[2]; // 0 = left, 1 = right
};

struct SpaceState {
    uint64_t   obj_id = 0;
    XrSpace    handle = XR_NULL_HANDLE;
    XrSession  session = XR_NULL_HANDLE;
    XrInstance instance = XR_NULL_HANDLE;
    bool       is_action_space = false;
    XrAction   action = XR_NULL_HANDLE;
    int        subaction_side = -1; // 0 = left, 1 = right, -1 = unspecified
    int        side = -1;           // resolved 0 = left, 1 = right, -1 = not a controller space
    int        priority = 0;        // 2 = grip/pose, 1 = aim/pose, 0 = none
    XrPosef    pose_in_action_space{{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    int        in_use = 0;
    bool       retiring = false;
};

struct ActionSetMeta {
    uint64_t   obj_id = 0;
    XrInstance instance = XR_NULL_HANDLE;
};

struct ActionMeta {
    uint64_t    obj_id = 0;
    XrInstance  instance = XR_NULL_HANDLE;
    XrActionSet action_set = XR_NULL_HANDLE;
};

struct HandTrackerState {
    uint64_t         obj_id = 0;
    XrHandTrackerEXT handle = XR_NULL_HANDLE;
    XrSession        session = XR_NULL_HANDLE;
    XrInstance       instance = XR_NULL_HANDLE;
    int              side = -1; // 0 = left, 1 = right
    bool             retiring = false;
};

struct LayerGlobals {
    // Lock ordering: ht_switch_mu (outer) -> mu (inner). Never acquire ht_switch_mu while holding mu.
    std::mutex ht_switch_mu;
    std::mutex mu;
    std::condition_variable space_cv;

    PFN_xrGetInstanceProcAddr real_gipa = nullptr;
    uint64_t next_obj_id = 1;
    int active_simultaneous_count = 0;

    std::unordered_map<XrInstance, InstanceState>          instances;
    std::unordered_map<XrSession, SessionState>            sessions;
    std::unordered_map<XrSpace, SpaceState>                spaces;
    std::unordered_map<XrActionSet, ActionSetMeta>         action_sets;
    std::unordered_map<XrAction, ActionMeta>               actions;
    std::unordered_map<XrHandTrackerEXT, HandTrackerState> hand_trackers;

    TestConfigOverrides test_cfg;
};

LayerGlobals& G() {
    static LayerGlobals g;
    return g;
}

uint64_t alloc_obj_id_locked() {
    return G().next_obj_id++;
}

std::string read_sysprop(const char* key) {
#ifdef __ANDROID__
    char buf[PROP_VALUE_MAX] = {};
    int n = __system_property_get(key, buf);
    if (n <= 0) return {};
    return std::string(buf, static_cast<size_t>(n));
#else
    (void)key;
    return {};
#endif
}

struct SuppressConfig {
    bool  enabled = true;
    float on_m = 0.13f;
    float off_m = 0.16f;
};

SuppressConfig get_suppress_config() {
    SuppressConfig cfg;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        if (G().test_cfg.active) {
            cfg.enabled = G().test_cfg.suppress_held;
            cfg.on_m    = G().test_cfg.suppress_on_m;
            cfg.off_m   = G().test_cfg.suppress_off_m;
            return cfg;
        }
    }
    const std::string en = read_sysprop(kPropSuppressHeld);
    if (en == "0") {
        cfg.enabled = false;
        return cfg;
    }
    const std::string cm_str = read_sysprop(kPropSuppressCm);
    if (!cm_str.empty()) {
        const float cm = std::strtof(cm_str.c_str(), nullptr);
        if (std::isfinite(cm) && cm >= 3.0f && cm <= 35.0f) {
            cfg.on_m  = cm * 0.01f;
            cfg.off_m = (cm + 3.0f) * 0.01f;
        }
    }
    return cfg;
}

bool is_controller_primary_input(XrInstance inst, PFN_xrGetActiveInputDeviceTypePico pfn_get_active) {
    {
        std::lock_guard<std::mutex> lk(G().mu);
        if (G().test_cfg.active && G().test_cfg.active_input_prop >= 0) {
            return G().test_cfg.active_input_prop == 0;
        }
    }
    if (pfn_get_active != nullptr && inst != XR_NULL_HANDLE) {
        int32_t active_type = 0;
        if (pfn_get_active(inst, &active_type) == XR_SUCCESS && (active_type == 1 || active_type == 2)) {
            return active_type == 1;
        }
    }
    const std::string prop = read_sysprop(kPropActiveInputDev);
    return prop == "0";
}

bool path_to_string(XrInstance inst, PFN_xrPathToString pfn, XrPath path, std::string& out) {
    out.clear();
    if (!pfn || inst == XR_NULL_HANDLE || path == XR_NULL_PATH) return false;
    uint32_t count = 0;
    if (pfn(inst, path, 0, &count, nullptr) != XR_SUCCESS || count == 0 || count > 512) {
        return false;
    }
    std::string buf(count, '\0');
    uint32_t written = 0;
    if (pfn(inst, path, count, &written, buf.data()) != XR_SUCCESS) {
        return false;
    }
    if (!buf.empty() && buf.back() == '\0') {
        buf.pop_back();
    }
    out = std::move(buf);
    return true;
}

template <typename Fn>
Fn resolve_fn(PFN_xrGetInstanceProcAddr gipa, XrInstance inst, const char* name) {
    PFN_xrVoidFunction fn = nullptr;
    if (!gipa || gipa(inst, name, &fn) != XR_SUCCESS) {
        return nullptr;
    }
    return reinterpret_cast<Fn>(fn);
}

bool runtime_advertises_native_meta(PFN_xrGetInstanceProcAddr gipa) {
    auto real_enum = resolve_fn<PFN_xrEnumerateInstanceExtensionProperties>(
        gipa, XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties");
    if (!real_enum) return false;
    uint32_t count = 0;
    if (!XR_SUCCEEDED(real_enum(nullptr, 0, &count, nullptr)) || count == 0) {
        return false;
    }
    std::vector<XrExtensionProperties> props(count);
    for (auto& ep : props) {
        std::memset(&ep, 0, sizeof(ep));
        ep.type = XR_TYPE_EXTENSION_PROPERTIES;
    }
    uint32_t written = 0;
    if (!XR_SUCCEEDED(real_enum(nullptr, count, &written, props.data()))) {
        return false;
    }
    props.resize(std::min<size_t>(written, props.size()));
    for (const auto& ep : props) {
        if (std::strcmp(ep.extensionName, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME) == 0) {
            return true;
        }
    }
    return false;
}

bool ends_with(const std::string& s, const char* suffix) {
    const size_t slen = std::strlen(suffix);
    return s.size() >= slen && s.compare(s.size() - slen, slen, suffix) == 0;
}

bool starts_with(const std::string& s, const char* prefix) {
    const size_t plen = std::strlen(prefix);
    return s.size() >= plen && s.compare(0, plen, prefix) == 0;
}

bool vec3_finite(const XrVector3f& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool vec3_nonzero(const XrVector3f& v) {
    return v.x != 0.0f || v.y != 0.0f || v.z != 0.0f;
}

bool quat_finite(const XrQuaternionf& q) {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

float vec3_dist(const XrVector3f& a, const XrVector3f& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Recover action space origin in baseSpace when the app supplied a non-identity poseInActionSpace.
// Returns false if a non-zero translation offset cannot be rotated due to missing/invalid orientation.
bool recover_action_origin(const XrPosef& located_pose,
                           XrFlags64 location_flags,
                           const XrPosef& pose_in_action,
                           XrVector3f& out_origin) {
    const XrVector3f& off = pose_in_action.position;
    if (!vec3_finite(off)) {
        return false;
    }
    if (!vec3_nonzero(off)) {
        out_origin = located_pose.position;
        return true;
    }
    if ((location_flags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) == 0) {
        return false;
    }
    XrQuaternionf ql = located_pose.orientation;
    XrQuaternionf qo = pose_in_action.orientation;
    if (!quat_finite(ql) || !quat_finite(qo)) {
        return false;
    }
    const float ln = std::sqrt(ql.x * ql.x + ql.y * ql.y + ql.z * ql.z + ql.w * ql.w);
    const float on = std::sqrt(qo.x * qo.x + qo.y * qo.y + qo.z * qo.z + qo.w * qo.w);
    if (ln < 1e-6f || on < 1e-6f) {
        return false;
    }
    ql.x /= ln; ql.y /= ln; ql.z /= ln; ql.w /= ln;
    qo.x /= on; qo.y /= on; qo.z /= on; qo.w /= on;

    // qa = ql * conj(qo)
    const float qox = -qo.x, qoy = -qo.y, qoz = -qo.z, qow = qo.w;
    const float ax = ql.w * qox + ql.x * qow + ql.y * qoz - ql.z * qoy;
    const float ay = ql.w * qoy - ql.x * qoz + ql.y * qow + ql.z * qox;
    const float az = ql.w * qoz + ql.x * qoy - ql.y * qox + ql.z * qow;
    const float aw = ql.w * qow - ql.x * qox - ql.y * qoy - ql.z * qoz;

    const float tx = 2.0f * (ay * off.z - az * off.y);
    const float ty = 2.0f * (az * off.x - ax * off.z);
    const float tz = 2.0f * (ax * off.y - ay * off.x);
    const float rx = off.x + aw * tx + (ay * tz - az * ty);
    const float ry = off.y + aw * ty + (az * tx - ax * tz);
    const float rz = off.z + aw * tz + (ax * ty - ay * tx);

    out_origin = {
        located_pose.position.x - rx,
        located_pose.position.y - ry,
        located_pose.position.z - rz
    };
    return vec3_finite(out_origin);
}

void rebuild_ctrl_actions_locked(InstanceState& inst) {
    inst.ctrl_actions.clear();
    for (const auto& pkv : inst.profile_ctrl_actions) {
        for (const auto& akv : pkv.second) {
            auto& dst = inst.ctrl_actions[akv.first];
            if (dst.priority == 0) {
                dst = akv.second;
            } else {
                if (dst.side != akv.second.side) {
                    dst.side = 2;
                }
                dst.priority = std::max(dst.priority, akv.second.priority);
            }
        }
    }
}

void classify_space_locked(const InstanceState& inst, SpaceState& sp) {
    sp.side = -1;
    sp.priority = 0;
    if (!sp.is_action_space || !inst.multimodal_enabled || inst.native_meta_passthrough) {
        return;
    }
    auto ait = inst.ctrl_actions.find(sp.action);
    if (ait == inst.ctrl_actions.end() || ait->second.priority <= 0) {
        return;
    }
    int resolved = (sp.subaction_side == 0 || sp.subaction_side == 1) ? sp.subaction_side : ait->second.side;
    if (resolved == 0 || resolved == 1) {
        sp.side = resolved;
        sp.priority = ait->second.priority;
    }
}

// Recompute controller space classifications for every live session of `instance` whenever
// interaction profile bindings change or actions/actionSets are destroyed.
void reclassify_instance_spaces_locked(XrInstance instance) {
    auto iit = G().instances.find(instance);
    if (iit == G().instances.end()) return;
    for (auto& skv : G().sessions) {
        if (skv.second.instance == instance) {
            skv.second.ctrl_spaces[0].clear();
            skv.second.ctrl_spaces[1].clear();
        }
    }
    for (auto& spkv : G().spaces) {
        SpaceState& sp = spkv.second;
        if (sp.instance != instance || sp.retiring) continue;
        classify_space_locked(iit->second, sp);
        if (sp.side == 0 || sp.side == 1) {
            auto sit = G().sessions.find(sp.session);
            if (sit != G().sessions.end() && !sit->second.retiring) {
                sit->second.ctrl_spaces[sp.side].push_back(sp.handle);
            }
        }
    }
}

void remove_session_spaces_locked(XrSession session) {
    for (auto it = G().spaces.begin(); it != G().spaces.end(); ) {
        if (it->second.session == session) {
            it = G().spaces.erase(it);
        } else {
            ++it;
        }
    }
}

void remove_instance_actions_locked(XrInstance instance) {
    for (auto it = G().actions.begin(); it != G().actions.end(); ) {
        if (it->second.instance == instance) {
            it = G().actions.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = G().action_sets.begin(); it != G().action_sets.end(); ) {
        if (it->second.instance == instance) {
            it = G().action_sets.erase(it);
        } else {
            ++it;
        }
    }
}

// ============================================================================
// Wrapped OpenXR API functions
// ============================================================================

XRAPI_ATTR XrResult XRAPI_CALL mm_xrEnumerateInstanceExtensionProperties(
    const char*            layerName,
    uint32_t               propertyCapacityInput,
    uint32_t*              propertyCountOutput,
    XrExtensionProperties* properties) {
    if (!propertyCountOutput) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrGetInstanceProcAddr gipa = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        gipa = G().real_gipa;
    }
    auto real_enum = resolve_fn<PFN_xrEnumerateInstanceExtensionProperties>(
        gipa, XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties");
    if (!real_enum) {
        return XR_ERROR_RUNTIME_FAILURE;
    }

    if (layerName != nullptr) {
        return real_enum(layerName, propertyCapacityInput, propertyCountOutput, properties);
    }

    uint32_t base_count = 0;
    XrResult r = real_enum(nullptr, 0, &base_count, nullptr);
    if (!XR_SUCCEEDED(r)) {
        return r;
    }

    std::vector<XrExtensionProperties> base_props(base_count);
    for (auto& ep : base_props) {
        std::memset(&ep, 0, sizeof(ep));
        ep.type = XR_TYPE_EXTENSION_PROPERTIES;
    }
    uint32_t actual_base = 0;
    if (base_count > 0) {
        r = real_enum(nullptr, base_count, &actual_base, base_props.data());
        if (!XR_SUCCEEDED(r)) {
            return r;
        }
        base_props.resize(std::min<size_t>(actual_base, base_props.size()));
    }

    bool already_present = false;
    for (const auto& ep : base_props) {
        if (std::strcmp(ep.extensionName, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME) == 0) {
            already_present = true;
            break;
        }
    }

    const uint32_t total_count = static_cast<uint32_t>(base_props.size()) + (already_present ? 0u : 1u);
    *propertyCountOutput = total_count;

    if (propertyCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (propertyCapacityInput < total_count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (!properties) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    for (size_t i = 0; i < base_props.size(); ++i) {
        void* orig_next = properties[i].next;
        properties[i] = base_props[i];
        properties[i].next = orig_next;
    }
    if (!already_present) {
        XrExtensionProperties& dst = properties[base_props.size()];
        void* orig_next = dst.next;
        std::memset(&dst, 0, sizeof(dst));
        dst.type = XR_TYPE_EXTENSION_PROPERTIES;
        dst.next = orig_next;
        std::strncpy(dst.extensionName, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME,
                     XR_MAX_EXTENSION_NAME_SIZE - 1);
        dst.extensionName[XR_MAX_EXTENSION_NAME_SIZE - 1] = '\0';
        dst.extensionVersion = XR_META_simultaneous_hands_and_controllers_SPEC_VERSION;
    }
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateInstance(
    const XrInstanceCreateInfo* createInfo,
    XrInstance*                 instance) {
    if (!createInfo || !instance) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrGetInstanceProcAddr gipa = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        gipa = G().real_gipa;
    }
    auto real_create = resolve_fn<PFN_xrCreateInstance>(gipa, XR_NULL_HANDLE, "xrCreateInstance");
    if (!real_create) {
        return XR_ERROR_RUNTIME_FAILURE;
    }

    bool wants_multimodal = false;
    bool has_pico_ctrl_ext = false;
    std::vector<const char*> filtered_exts;
    if (createInfo->enabledExtensionCount > 0 && createInfo->enabledExtensionNames != nullptr) {
        filtered_exts.reserve(createInfo->enabledExtensionCount + 1);
        for (uint32_t i = 0; i < createInfo->enabledExtensionCount; ++i) {
            const char* ext = createInfo->enabledExtensionNames[i];
            if (!ext) continue;
            if (std::strcmp(ext, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME) == 0) {
                wants_multimodal = true;
                continue;
            }
            if (std::strcmp(ext, XR_PICO_ANDROID_CONTROLLER_FUNCTION_EXT_ENABLE_NAME) == 0) {
                has_pico_ctrl_ext = true;
            }
            filtered_exts.push_back(ext);
        }
    }

    const bool native_meta = wants_multimodal && runtime_advertises_native_meta(gipa);

    XrResult res = XR_ERROR_RUNTIME_FAILURE;
    if (wants_multimodal && !native_meta) {
        auto pfn_mark = resolve_fn<PFN_xrMarkApiClass>(gipa, XR_NULL_HANDLE, "xrMarkApiClass");
        if (pfn_mark) {
            pfn_mark(kPicoApiClassOnlyBit);
        }
        if (!has_pico_ctrl_ext) {
            filtered_exts.push_back(XR_PICO_ANDROID_CONTROLLER_FUNCTION_EXT_ENABLE_NAME);
        }
        XrInstanceCreateInfo mod_ci = *createInfo;
        mod_ci.enabledExtensionCount = static_cast<uint32_t>(filtered_exts.size());
        mod_ci.enabledExtensionNames = filtered_exts.empty() ? nullptr : filtered_exts.data();
        res = real_create(&mod_ci, instance);
        if (res == XR_ERROR_EXTENSION_NOT_PRESENT && !has_pico_ctrl_ext) {
            filtered_exts.pop_back();
            mod_ci.enabledExtensionCount = static_cast<uint32_t>(filtered_exts.size());
            mod_ci.enabledExtensionNames = filtered_exts.empty() ? nullptr : filtered_exts.data();
            res = real_create(&mod_ci, instance);
        }
    } else {
        res = real_create(createInfo, instance);
    }

    if (!XR_SUCCEEDED(res) || *instance == XR_NULL_HANDLE) {
        return res;
    }

    InstanceState st;
    st.handle                      = *instance;
    st.multimodal_enabled          = wants_multimodal;
    st.native_meta_passthrough     = native_meta;
    st.app_requested_pico_ctrl_ext = has_pico_ctrl_ext;
    st.pfn_destroy_instance        = resolve_fn<PFN_xrDestroyInstance>(gipa, *instance, "xrDestroyInstance");
    st.pfn_get_system_properties   = resolve_fn<PFN_xrGetSystemProperties>(gipa, *instance, "xrGetSystemProperties");
    st.pfn_create_session          = resolve_fn<PFN_xrCreateSession>(gipa, *instance, "xrCreateSession");
    st.pfn_destroy_session         = resolve_fn<PFN_xrDestroySession>(gipa, *instance, "xrDestroySession");
    st.pfn_poll_event              = resolve_fn<PFN_xrPollEvent>(gipa, *instance, "xrPollEvent");
    st.pfn_path_to_string          = resolve_fn<PFN_xrPathToString>(gipa, *instance, "xrPathToString");
    st.pfn_suggest_bindings        = resolve_fn<PFN_xrSuggestInteractionProfileBindings>(gipa, *instance, "xrSuggestInteractionProfileBindings");
    st.pfn_create_action_set       = resolve_fn<PFN_xrCreateActionSet>(gipa, *instance, "xrCreateActionSet");
    st.pfn_destroy_action_set      = resolve_fn<PFN_xrDestroyActionSet>(gipa, *instance, "xrDestroyActionSet");
    st.pfn_create_action           = resolve_fn<PFN_xrCreateAction>(gipa, *instance, "xrCreateAction");
    st.pfn_destroy_action          = resolve_fn<PFN_xrDestroyAction>(gipa, *instance, "xrDestroyAction");
    st.pfn_create_reference_space  = resolve_fn<PFN_xrCreateReferenceSpace>(gipa, *instance, "xrCreateReferenceSpace");
    st.pfn_create_action_space     = resolve_fn<PFN_xrCreateActionSpace>(gipa, *instance, "xrCreateActionSpace");
    st.pfn_destroy_space           = resolve_fn<PFN_xrDestroySpace>(gipa, *instance, "xrDestroySpace");
    st.pfn_locate_space            = resolve_fn<PFN_xrLocateSpace>(gipa, *instance, "xrLocateSpace");
    st.pfn_create_hand_tracker     = resolve_fn<PFN_xrCreateHandTrackerEXT>(gipa, *instance, "xrCreateHandTrackerEXT");
    st.pfn_destroy_hand_tracker    = resolve_fn<PFN_xrDestroyHandTrackerEXT>(gipa, *instance, "xrDestroyHandTrackerEXT");
    st.pfn_locate_hand_joints      = resolve_fn<PFN_xrLocateHandJointsEXT>(gipa, *instance, "xrLocateHandJointsEXT");

    if (wants_multimodal && native_meta) {
        st.pfn_native_resume_mm = resolve_fn<PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA>(
            gipa, *instance, "xrResumeSimultaneousHandsAndControllersTrackingMETA");
        st.pfn_native_pause_mm = resolve_fn<PFN_xrPauseSimultaneousHandsAndControllersTrackingMETA>(
            gipa, *instance, "xrPauseSimultaneousHandsAndControllersTrackingMETA");
        st.multimodal_supported = (st.pfn_native_resume_mm != nullptr && st.pfn_native_pause_mm != nullptr);
        MM_LOGI("xrCreateInstance: native runtime XR_META_simultaneous_hands_and_controllers PASSTHROUGH (instance=0x%llx)",
                static_cast<unsigned long long>(*instance));
    } else if (wants_multimodal) {
        st.pfn_set_app_ht       = resolve_fn<PFN_xrSetAppHandTrackingEnabledPico>(gipa, *instance, "xrSetAppHandTrackingEnabledPico");
        st.pfn_get_active_input = resolve_fn<PFN_xrGetActiveInputDeviceTypePico>(gipa, *instance, "xrGetActiveInputDeviceTypePico");
        st.multimodal_supported = (st.pfn_set_app_ht != nullptr);
        MM_LOGI("xrCreateInstance: XR_META_simultaneous_hands_and_controllers ENABLED (instance=0x%llx, supported=%d, setAppHT=%p, getActive=%p)",
                static_cast<unsigned long long>(*instance),
                st.multimodal_supported ? 1 : 0,
                reinterpret_cast<void*>(st.pfn_set_app_ht),
                reinterpret_cast<void*>(st.pfn_get_active_input));
    }

    {
        std::lock_guard<std::mutex> lk(G().mu);
        st.obj_id = alloc_obj_id_locked();
        G().instances[*instance] = std::move(st);
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrDestroyInstance(XrInstance instance) {
    std::lock_guard<std::mutex> slk(G().ht_switch_mu);

    uint64_t expected_obj_id = 0;
    PFN_xrDestroyInstance pfn_destroy = nullptr;
    PFN_xrSetAppHandTrackingEnabledPico pfn_set_app_ht = nullptr;
    PFN_xrGetActiveInputDeviceTypePico pfn_get_active = nullptr;
    bool native_passthrough = false;
    int inst_resumed_sessions = 0;
    int total_resumed_before = 0;

    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) {
            expected_obj_id = it->second.obj_id;
            pfn_destroy = it->second.pfn_destroy_instance;
            pfn_set_app_ht = it->second.pfn_set_app_ht;
            pfn_get_active = it->second.pfn_get_active_input;
            native_passthrough = it->second.native_meta_passthrough;
        }
        total_resumed_before = G().active_simultaneous_count;
        for (const auto& skv : G().sessions) {
            if (skv.second.instance == instance && skv.second.simultaneous_resumed) {
                ++inst_resumed_sessions;
            }
        }
    }

    if (!pfn_destroy) {
        PFN_xrGetInstanceProcAddr gipa = nullptr;
        {
            std::lock_guard<std::mutex> lk(G().mu);
            gipa = G().real_gipa;
        }
        pfn_destroy = resolve_fn<PFN_xrDestroyInstance>(gipa, instance, "xrDestroyInstance");
    }
    if (!pfn_destroy) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const bool will_drop_to_zero =
        (!native_passthrough && inst_resumed_sessions > 0 && inst_resumed_sessions >= total_resumed_before);
    bool disabled_hw = false;
    if (will_drop_to_zero && pfn_set_app_ht && is_controller_primary_input(instance, pfn_get_active)) {
        if (XR_SUCCEEDED(pfn_set_app_ht(instance, XR_FALSE))) {
            disabled_hw = true;
            MM_LOGI("xrDestroyInstance: paused multimodal hand tracking cleanly");
        }
    }

    const XrResult res = pfn_destroy(instance);
    if (!XR_SUCCEEDED(res)) {
        if (disabled_hw && pfn_set_app_ht) {
            pfn_set_app_ht(instance, XR_TRUE);
        }
        return res;
    }

    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto iit = G().instances.find(instance);
        if (iit != G().instances.end() && iit->second.obj_id == expected_obj_id) {
            for (auto sit = G().sessions.begin(); sit != G().sessions.end(); ) {
                if (sit->second.instance == instance) {
                    if (sit->second.simultaneous_resumed && G().active_simultaneous_count > 0) {
                        --G().active_simultaneous_count;
                    }
                    remove_session_spaces_locked(sit->first);
                    sit = G().sessions.erase(sit);
                } else {
                    ++sit;
                }
            }
            for (auto hit = G().hand_trackers.begin(); hit != G().hand_trackers.end(); ) {
                if (hit->second.instance == instance) {
                    hit = G().hand_trackers.erase(hit);
                } else {
                    ++hit;
                }
            }
            for (auto sp = G().spaces.begin(); sp != G().spaces.end(); ) {
                if (sp->second.instance == instance) {
                    sp = G().spaces.erase(sp);
                } else {
                    ++sp;
                }
            }
            remove_instance_actions_locked(instance);
            G().instances.erase(iit);
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrGetSystemProperties(
    XrInstance          instance,
    XrSystemId          systemId,
    XrSystemProperties* properties) {
    if (!properties) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrGetSystemProperties pfn_gsp = nullptr;
    bool mm_supported = false;
    bool native_passthrough = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) {
            pfn_gsp = it->second.pfn_get_system_properties;
            mm_supported = it->second.multimodal_supported;
            native_passthrough = it->second.native_meta_passthrough;
        }
    }
    if (!pfn_gsp) {
        PFN_xrGetInstanceProcAddr gipa = nullptr;
        {
            std::lock_guard<std::mutex> lk(G().mu);
            gipa = G().real_gipa;
        }
        pfn_gsp = resolve_fn<PFN_xrGetSystemProperties>(gipa, instance, "xrGetSystemProperties");
    }
    if (!pfn_gsp) {
        return XR_ERROR_HANDLE_INVALID;
    }

    if (native_passthrough) {
        return pfn_gsp(instance, systemId, properties);
    }

    struct SavedNode {
        XrBaseOutStructure* prev;
        XrBaseOutStructure* node;
    };
    std::vector<SavedNode> unlinked;
    XrBaseOutStructure* prev = reinterpret_cast<XrBaseOutStructure*>(properties);
    XrBaseOutStructure* cur = prev->next;
    while (cur != nullptr) {
        if (cur->type == XR_TYPE_SYSTEM_SIMULTANEOUS_HANDS_AND_CONTROLLERS_PROPERTIES_META) {
            unlinked.push_back({prev, cur});
            prev->next = cur->next;
            cur = cur->next;
        } else {
            prev = cur;
            cur = cur->next;
        }
    }

    const XrResult res = pfn_gsp(instance, systemId, properties);

    for (auto it = unlinked.rbegin(); it != unlinked.rend(); ++it) {
        it->node->next = it->prev->next;
        it->prev->next = it->node;
        if (XR_SUCCEEDED(res)) {
            auto* mm_props = reinterpret_cast<XrSystemSimultaneousHandsAndControllersPropertiesMETA*>(it->node);
            mm_props->supportsSimultaneousHandsAndControllers = mm_supported ? XR_TRUE : XR_FALSE;
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateSession(
    XrInstance  instance,
    const void* createInfo,
    XrSession*  session) {
    PFN_xrCreateSession pfn_create = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) {
            pfn_create = it->second.pfn_create_session;
        }
    }
    if (!pfn_create) {
        PFN_xrGetInstanceProcAddr gipa = nullptr;
        {
            std::lock_guard<std::mutex> lk(G().mu);
            gipa = G().real_gipa;
        }
        pfn_create = resolve_fn<PFN_xrCreateSession>(gipa, instance, "xrCreateSession");
    }
    if (!pfn_create) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_create(instance, createInfo, session);
    if (XR_SUCCEEDED(res) && session && *session != XR_NULL_HANDLE) {
        std::lock_guard<std::mutex> lk(G().mu);
        SessionState ss;
        ss.obj_id = alloc_obj_id_locked();
        ss.handle = *session;
        ss.instance = instance;
        ss.simultaneous_resumed = false; // OpenXR spec: always starts paused
        G().sessions[*session] = std::move(ss);
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrDestroySession(XrSession session) {
    std::lock_guard<std::mutex> slk(G().ht_switch_mu);

    uint64_t expected_obj_id = 0;
    PFN_xrDestroySession pfn_destroy = nullptr;
    PFN_xrSetAppHandTrackingEnabledPico pfn_set_app_ht = nullptr;
    PFN_xrGetActiveInputDeviceTypePico pfn_get_active = nullptr;
    XrInstance inst = XR_NULL_HANDLE;
    bool native_passthrough = false;
    bool was_resumed = false;

    {
        std::unique_lock<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit == G().sessions.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        expected_obj_id = sit->second.obj_id;
        sit->second.retiring = true;
        ++sit->second.suppress_gen;
        inst = sit->second.instance;
        was_resumed = sit->second.simultaneous_resumed;
        for (auto& sp : G().spaces) {
            if (sp.second.session == session) {
                sp.second.retiring = true;
            }
        }
        G().space_cv.wait(lk, [session] {
            for (const auto& sp : G().spaces) {
                if (sp.second.session == session && sp.second.in_use > 0) return false;
            }
            return true;
        });
        auto iit = G().instances.find(inst);
        if (iit != G().instances.end()) {
            pfn_destroy = iit->second.pfn_destroy_session;
            pfn_set_app_ht = iit->second.pfn_set_app_ht;
            pfn_get_active = iit->second.pfn_get_active_input;
            native_passthrough = iit->second.native_meta_passthrough;
        }
    }

    if (!pfn_destroy) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && sit->second.obj_id == expected_obj_id) {
            sit->second.retiring = false;
        }
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_destroy(session);
    if (!XR_SUCCEEDED(res)) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && sit->second.obj_id == expected_obj_id) {
            sit->second.retiring = false;
            for (auto& sp : G().spaces) {
                if (sp.second.session == session) {
                    sp.second.retiring = false;
                }
            }
        }
        return res;
    }

    bool need_disable_ht = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && sit->second.obj_id == expected_obj_id) {
            if (!native_passthrough && was_resumed && G().active_simultaneous_count > 0) {
                --G().active_simultaneous_count;
                if (G().active_simultaneous_count == 0) {
                    need_disable_ht = true;
                }
            }
            remove_session_spaces_locked(session);
            G().sessions.erase(sit);
            for (auto hit = G().hand_trackers.begin(); hit != G().hand_trackers.end(); ) {
                if (hit->second.session == session) {
                    hit = G().hand_trackers.erase(hit);
                } else {
                    ++hit;
                }
            }
        }
    }

    if (need_disable_ht && pfn_set_app_ht && is_controller_primary_input(inst, pfn_get_active)) {
        pfn_set_app_ht(inst, XR_FALSE);
        MM_LOGI("xrDestroySession: disabled controller-mode multimodal hand tracking");
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrPollEvent(XrInstance instance, XrEventDataBuffer* eventData) {
    PFN_xrPollEvent pfn_poll = nullptr;
    bool native_passthrough = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) {
            pfn_poll = it->second.pfn_poll_event;
            native_passthrough = it->second.native_meta_passthrough;
        }
    }
    if (!pfn_poll) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_poll(instance, eventData);
    if (!native_passthrough && XR_SUCCEEDED(res) && eventData &&
        eventData->type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
        const auto* ev = reinterpret_cast<const XrEventDataSessionStateChanged*>(eventData);
        if (ev->state == XR_SESSION_STATE_FOCUSED) {
            std::lock_guard<std::mutex> slk(G().ht_switch_mu);
            PFN_xrSetAppHandTrackingEnabledPico pfn_set_app_ht = nullptr;
            bool should_reassert = false;
            {
                std::lock_guard<std::mutex> lk(G().mu);
                auto sit = G().sessions.find(ev->session);
                if (sit != G().sessions.end() && !sit->second.retiring && sit->second.simultaneous_resumed) {
                    auto iit = G().instances.find(sit->second.instance);
                    if (iit != G().instances.end() && !iit->second.native_meta_passthrough &&
                        iit->second.multimodal_supported && iit->second.pfn_set_app_ht) {
                        pfn_set_app_ht = iit->second.pfn_set_app_ht;
                        should_reassert = true;
                    }
                }
            }
            if (should_reassert && pfn_set_app_ht) {
                pfn_set_app_ht(instance, XR_TRUE);
                MM_LOGI("xrPollEvent(FOCUSED): re-asserted multimodal hand tracking for session=0x%llx",
                        static_cast<unsigned long long>(ev->session));
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateActionSet(
    XrInstance   instance,
    const void*  createInfo,
    XrActionSet* actionSet) {
    PFN_xrCreateActionSet pfn = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) pfn = it->second.pfn_create_action_set;
    }
    if (!pfn) return XR_ERROR_HANDLE_INVALID;
    const XrResult res = pfn(instance, createInfo, actionSet);
    if (XR_SUCCEEDED(res) && actionSet && *actionSet != XR_NULL_HANDLE) {
        std::lock_guard<std::mutex> lk(G().mu);
        G().action_sets[*actionSet] = {alloc_obj_id_locked(), instance};
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrDestroyActionSet(XrActionSet actionSet) {
    uint64_t expected_obj_id = 0;
    XrInstance owner = XR_NULL_HANDLE;
    PFN_xrDestroyActionSet pfn = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto asit = G().action_sets.find(actionSet);
        if (asit != G().action_sets.end()) {
            expected_obj_id = asit->second.obj_id;
            owner = asit->second.instance;
            auto iit = G().instances.find(owner);
            if (iit != G().instances.end()) pfn = iit->second.pfn_destroy_action_set;
        }
    }
    if (!pfn) return XR_ERROR_HANDLE_INVALID;
    const XrResult res = pfn(actionSet);
    if (XR_SUCCEEDED(res)) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto asit = G().action_sets.find(actionSet);
        if (asit != G().action_sets.end() && asit->second.obj_id == expected_obj_id) {
            G().action_sets.erase(asit);
            std::vector<XrAction> removed_actions;
            for (auto ait = G().actions.begin(); ait != G().actions.end(); ) {
                if (ait->second.action_set == actionSet && ait->second.instance == owner) {
                    removed_actions.push_back(ait->first);
                    ait = G().actions.erase(ait);
                } else {
                    ++ait;
                }
            }
            auto iit = G().instances.find(owner);
            if (iit != G().instances.end() && !removed_actions.empty()) {
                for (XrAction a : removed_actions) {
                    for (auto& pkv : iit->second.profile_ctrl_actions) {
                        pkv.second.erase(a);
                    }
                }
                rebuild_ctrl_actions_locked(iit->second);
                reclassify_instance_spaces_locked(owner);
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateAction(
    XrActionSet actionSet,
    const void* createInfo,
    XrAction*   action) {
    XrInstance owner = XR_NULL_HANDLE;
    PFN_xrCreateAction pfn = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto asit = G().action_sets.find(actionSet);
        if (asit != G().action_sets.end()) {
            owner = asit->second.instance;
            auto iit = G().instances.find(owner);
            if (iit != G().instances.end()) pfn = iit->second.pfn_create_action;
        }
    }
    if (!pfn) return XR_ERROR_HANDLE_INVALID;
    const XrResult res = pfn(actionSet, createInfo, action);
    if (XR_SUCCEEDED(res) && action && *action != XR_NULL_HANDLE) {
        std::lock_guard<std::mutex> lk(G().mu);
        G().actions[*action] = {alloc_obj_id_locked(), owner, actionSet};
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrDestroyAction(XrAction action) {
    uint64_t expected_obj_id = 0;
    XrInstance owner = XR_NULL_HANDLE;
    PFN_xrDestroyAction pfn_destroy = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto oit = G().actions.find(action);
        if (oit != G().actions.end()) {
            expected_obj_id = oit->second.obj_id;
            owner = oit->second.instance;
            auto iit = G().instances.find(owner);
            if (iit != G().instances.end()) {
                pfn_destroy = iit->second.pfn_destroy_action;
            }
        }
    }
    if (!pfn_destroy) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_destroy(action);
    if (XR_SUCCEEDED(res)) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto oit = G().actions.find(action);
        if (oit != G().actions.end() && oit->second.obj_id == expected_obj_id) {
            G().actions.erase(oit);
            auto iit = G().instances.find(owner);
            if (iit != G().instances.end()) {
                for (auto& pkv : iit->second.profile_ctrl_actions) {
                    pkv.second.erase(action);
                }
                rebuild_ctrl_actions_locked(iit->second);
                reclassify_instance_spaces_locked(owner);
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrSuggestInteractionProfileBindings(
    XrInstance                                 instance,
    const XrInteractionProfileSuggestedBinding* suggestedBindings) {
    PFN_xrSuggestInteractionProfileBindings pfn_suggest = nullptr;
    PFN_xrPathToString pfn_p2s = nullptr;
    bool mm_enabled = false;
    bool native_passthrough = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) {
            pfn_suggest = it->second.pfn_suggest_bindings;
            pfn_p2s = it->second.pfn_path_to_string;
            mm_enabled = it->second.multimodal_enabled;
            native_passthrough = it->second.native_meta_passthrough;
        }
    }
    if (!pfn_suggest) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_suggest(instance, suggestedBindings);
    if (!XR_SUCCEEDED(res) || !mm_enabled || native_passthrough || !suggestedBindings || !pfn_p2s) {
        return res;
    }

    std::string profile_str;
    const bool is_hand_profile =
        path_to_string(instance, pfn_p2s, suggestedBindings->interactionProfile, profile_str) &&
        (profile_str.find("hand_interaction") != std::string::npos);

    std::unordered_map<XrAction, CtrlActionHint> profile_hints;
    if (!is_hand_profile) {
        for (uint32_t i = 0; i < suggestedBindings->countSuggestedBindings; ++i) {
            const auto& b = suggestedBindings->suggestedBindings[i];
            std::string bpath;
            if (!path_to_string(instance, pfn_p2s, b.binding, bpath)) continue;
            int side = -1;
            if (starts_with(bpath, "/user/hand/left/")) {
                side = 0;
            } else if (starts_with(bpath, "/user/hand/right/")) {
                side = 1;
            } else {
                continue;
            }
            int prio = 0;
            if (ends_with(bpath, "/input/grip/pose")) {
                prio = 2;
            } else if (ends_with(bpath, "/input/aim/pose")) {
                prio = 1;
            } else {
                continue;
            }
            auto& dst = profile_hints[b.action];
            if (dst.priority == 0) {
                dst = {side, prio};
            } else {
                if (dst.side != side) dst.side = 2;
                dst.priority = std::max(dst.priority, prio);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto it = G().instances.find(instance);
        if (it != G().instances.end()) {
            if (profile_hints.empty()) {
                it->second.profile_ctrl_actions.erase(suggestedBindings->interactionProfile);
            } else {
                for (const auto& akv : profile_hints) {
                    if (G().actions.find(akv.first) == G().actions.end()) {
                        G().actions[akv.first] = {alloc_obj_id_locked(), instance, XR_NULL_HANDLE};
                    }
                }
                it->second.profile_ctrl_actions[suggestedBindings->interactionProfile] = std::move(profile_hints);
            }
            rebuild_ctrl_actions_locked(it->second);
            reclassify_instance_spaces_locked(instance);
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateReferenceSpace(
    XrSession   session,
    const void* createInfo,
    XrSpace*    space) {
    PFN_xrCreateReferenceSpace pfn = nullptr;
    XrInstance inst = XR_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && !sit->second.retiring) {
            inst = sit->second.instance;
            auto iit = G().instances.find(inst);
            if (iit != G().instances.end()) pfn = iit->second.pfn_create_reference_space;
        }
    }
    if (!pfn) return XR_ERROR_HANDLE_INVALID;
    const XrResult res = pfn(session, createInfo, space);
    if (XR_SUCCEEDED(res) && space && *space != XR_NULL_HANDLE) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && !sit->second.retiring) {
            SpaceState st;
            st.obj_id = alloc_obj_id_locked();
            st.handle = *space;
            st.session = session;
            st.instance = inst;
            st.is_action_space = false;
            G().spaces[*space] = st;
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateActionSpace(
    XrSession                      session,
    const XrActionSpaceCreateInfo* createInfo,
    XrSpace*                       space) {
    PFN_xrCreateActionSpace pfn_create = nullptr;
    PFN_xrPathToString pfn_p2s = nullptr;
    XrInstance inst = XR_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && !sit->second.retiring) {
            inst = sit->second.instance;
            auto iit = G().instances.find(inst);
            if (iit != G().instances.end()) {
                pfn_create = iit->second.pfn_create_action_space;
                pfn_p2s = iit->second.pfn_path_to_string;
            }
        }
    }
    if (!pfn_create) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_create(session, createInfo, space);
    if (XR_SUCCEEDED(res) && createInfo && space && *space != XR_NULL_HANDLE) {
        int subaction_side = -1;
        if (createInfo->subactionPath != XR_NULL_PATH && pfn_p2s) {
            std::string sp;
            if (path_to_string(inst, pfn_p2s, createInfo->subactionPath, sp)) {
                if (sp == "/user/hand/left") subaction_side = 0;
                else if (sp == "/user/hand/right") subaction_side = 1;
            }
        }
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        auto iit = G().instances.find(inst);
        if (sit != G().sessions.end() && !sit->second.retiring && iit != G().instances.end()) {
            SpaceState st;
            st.obj_id = alloc_obj_id_locked();
            st.handle = *space;
            st.session = session;
            st.instance = inst;
            st.is_action_space = true;
            st.action = createInfo->action;
            st.subaction_side = subaction_side;
            st.pose_in_action_space = createInfo->poseInActionSpace;
            classify_space_locked(iit->second, st);
            G().spaces[*space] = st;
            if (st.side == 0 || st.side == 1) {
                sit->second.ctrl_spaces[st.side].push_back(*space);
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrDestroySpace(XrSpace space) {
    uint64_t expected_obj_id = 0;
    PFN_xrDestroySpace pfn_destroy = nullptr;
    bool tracked = false;
    {
        std::unique_lock<std::mutex> lk(G().mu);
        auto spit = G().spaces.find(space);
        if (spit != G().spaces.end()) {
            tracked = true;
            expected_obj_id = spit->second.obj_id;
            spit->second.retiring = true;
            G().space_cv.wait(lk, [space, expected_obj_id] {
                auto it = G().spaces.find(space);
                return it == G().spaces.end() || it->second.obj_id != expected_obj_id || it->second.in_use == 0;
            });
            spit = G().spaces.find(space);
            if (spit != G().spaces.end() && spit->second.obj_id == expected_obj_id) {
                auto iit = G().instances.find(spit->second.instance);
                if (iit != G().instances.end()) {
                    pfn_destroy = iit->second.pfn_destroy_space;
                }
            }
        }
    }
    if (!pfn_destroy) {
        if (tracked) {
            std::lock_guard<std::mutex> lk(G().mu);
            auto spit = G().spaces.find(space);
            if (spit != G().spaces.end() && spit->second.obj_id == expected_obj_id) {
                spit->second.retiring = false;
            }
        }
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_destroy(space);
    if (tracked) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto spit = G().spaces.find(space);
        if (spit != G().spaces.end() && spit->second.obj_id == expected_obj_id) {
            if (XR_SUCCEEDED(res)) {
                auto sit = G().sessions.find(spit->second.session);
                if (sit != G().sessions.end()) {
                    for (int s = 0; s < 2; ++s) {
                        auto& vec = sit->second.ctrl_spaces[s];
                        vec.erase(std::remove(vec.begin(), vec.end(), space), vec.end());
                    }
                }
                G().spaces.erase(spit);
            } else {
                spit->second.retiring = false;
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrCreateHandTrackerEXT(
    XrSession                         session,
    const XrHandTrackerCreateInfoEXT* createInfo,
    XrHandTrackerEXT*                 handTracker) {
    PFN_xrCreateHandTrackerEXT pfn_create = nullptr;
    XrInstance inst = XR_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && !sit->second.retiring) {
            inst = sit->second.instance;
            auto iit = G().instances.find(inst);
            if (iit != G().instances.end()) {
                pfn_create = iit->second.pfn_create_hand_tracker;
            }
        }
    }
    if (!pfn_create) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_create(session, createInfo, handTracker);
    if (XR_SUCCEEDED(res) && createInfo && handTracker && *handTracker != XR_NULL_HANDLE) {
        std::lock_guard<std::mutex> lk(G().mu);
        HandTrackerState hts;
        hts.obj_id = alloc_obj_id_locked();
        hts.handle = *handTracker;
        hts.session = session;
        hts.instance = inst;
        hts.side = (createInfo->hand == XR_HAND_LEFT_EXT) ? 0 :
                   (createInfo->hand == XR_HAND_RIGHT_EXT) ? 1 : -1;
        G().hand_trackers[*handTracker] = hts;
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrDestroyHandTrackerEXT(XrHandTrackerEXT handTracker) {
    uint64_t expected_obj_id = 0;
    PFN_xrDestroyHandTrackerEXT pfn_destroy = nullptr;
    bool tracked = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto hit = G().hand_trackers.find(handTracker);
        if (hit != G().hand_trackers.end()) {
            tracked = true;
            expected_obj_id = hit->second.obj_id;
            hit->second.retiring = true;
            auto iit = G().instances.find(hit->second.instance);
            if (iit != G().instances.end()) {
                pfn_destroy = iit->second.pfn_destroy_hand_tracker;
            }
        }
    }
    if (!pfn_destroy) {
        if (tracked) {
            std::lock_guard<std::mutex> lk(G().mu);
            auto hit = G().hand_trackers.find(handTracker);
            if (hit != G().hand_trackers.end() && hit->second.obj_id == expected_obj_id) {
                hit->second.retiring = false;
            }
        }
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_destroy(handTracker);
    if (tracked) {
        std::lock_guard<std::mutex> lk(G().mu);
        auto hit = G().hand_trackers.find(handTracker);
        if (hit != G().hand_trackers.end() && hit->second.obj_id == expected_obj_id) {
            if (XR_SUCCEEDED(res)) {
                G().hand_trackers.erase(hit);
            } else {
                hit->second.retiring = false;
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrLocateHandJointsEXT(
    XrHandTrackerEXT                 handTracker,
    const XrHandJointsLocateInfoEXT* locateInfo,
    XrHandJointLocationsEXT*         locations) {
    struct LeasedSpace {
        XrSpace  space = XR_NULL_HANDLE;
        uint64_t obj_id = 0;
        int      priority = 0;
        XrPosef  pose_in_action_space{{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    };
    struct SpaceLeaseGuard {
        std::vector<LeasedSpace> list;
        ~SpaceLeaseGuard() {
            if (list.empty()) return;
            std::lock_guard<std::mutex> lk(G().mu);
            for (const auto& ls : list) {
                auto it = G().spaces.find(ls.space);
                if (it != G().spaces.end() && it->second.obj_id == ls.obj_id && it->second.in_use > 0) {
                    --it->second.in_use;
                }
            }
            G().space_cv.notify_all();
        }
    };

    PFN_xrLocateHandJointsEXT pfn_locate_ht = nullptr;
    PFN_xrLocateSpace pfn_locate_space = nullptr;
    XrSession session = XR_NULL_HANDLE;
    uint64_t session_obj_id = 0;
    uint64_t snap_suppress_gen = 0;
    int side = -1;
    bool sim_resumed = false;
    bool native_passthrough = false;
    bool prev_suppressed = false;
    SpaceLeaseGuard leases;

    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto hit = G().hand_trackers.find(handTracker);
        if (hit != G().hand_trackers.end() && !hit->second.retiring) {
            session = hit->second.session;
            side = hit->second.side;
            auto iit = G().instances.find(hit->second.instance);
            if (iit != G().instances.end()) {
                pfn_locate_ht = iit->second.pfn_locate_hand_joints;
                pfn_locate_space = iit->second.pfn_locate_space;
                native_passthrough = iit->second.native_meta_passthrough;
            }
            auto sit = G().sessions.find(session);
            if (!native_passthrough && sit != G().sessions.end() && !sit->second.retiring) {
                session_obj_id = sit->second.obj_id;
                sim_resumed = sit->second.simultaneous_resumed;
                snap_suppress_gen = sit->second.suppress_gen;
                if (sim_resumed && (side == 0 || side == 1)) {
                    prev_suppressed = sit->second.held_suppressed[side];
                    for (XrSpace sp_handle : sit->second.ctrl_spaces[side]) {
                        auto spit = G().spaces.find(sp_handle);
                        if (spit != G().spaces.end() && !spit->second.retiring) {
                            ++spit->second.in_use;
                            leases.list.push_back({
                                sp_handle,
                                spit->second.obj_id,
                                spit->second.priority,
                                spit->second.pose_in_action_space
                            });
                        }
                    }
                }
            }
        }
    }

    if (!pfn_locate_ht) {
        return XR_ERROR_HANDLE_INVALID;
    }

    const XrResult res = pfn_locate_ht(handTracker, locateInfo, locations);
    if (native_passthrough || !XR_SUCCEEDED(res) || !sim_resumed || !locateInfo || !locations ||
        locations->isActive != XR_TRUE || (side != 0 && side != 1)) {
        return res;
    }

    const SuppressConfig scfg = get_suppress_config();
    if (!scfg.enabled || leases.list.empty() || !pfn_locate_space) {
        return res;
    }

    std::stable_sort(leases.list.begin(), leases.list.end(),
                     [](const LeasedSpace& a, const LeasedSpace& b) { return a.priority > b.priority; });

    bool got_ctrl_pos = false;
    XrVector3f ctrl_origin{0.0f, 0.0f, 0.0f};
    const XrFlags64 req_ctrl_flags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    for (const auto& cand : leases.list) {
        XrSpaceLocation ctrl_loc{};
        ctrl_loc.type = XR_TYPE_SPACE_LOCATION;
        ctrl_loc.next = nullptr;
        const XrResult cres = pfn_locate_space(cand.space, locateInfo->baseSpace, locateInfo->time, &ctrl_loc);
        if (XR_SUCCEEDED(cres) &&
            (ctrl_loc.locationFlags & req_ctrl_flags) == req_ctrl_flags &&
            vec3_finite(ctrl_loc.pose.position) &&
            recover_action_origin(ctrl_loc.pose, ctrl_loc.locationFlags, cand.pose_in_action_space, ctrl_origin)) {
            got_ctrl_pos = true;
            break;
        }
    }

    bool new_suppressed = false;
    if (got_ctrl_pos &&
        locations->jointLocations != nullptr &&
        locations->jointCount > XR_HAND_JOINT_WRIST_EXT) {
        float min_d = 1e9f;
        const uint32_t check_joints[2] = {XR_HAND_JOINT_PALM_EXT, XR_HAND_JOINT_WRIST_EXT};
        for (uint32_t j : check_joints) {
            const auto& jl = locations->jointLocations[j];
            if ((jl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && vec3_finite(jl.pose.position)) {
                min_d = std::min(min_d, vec3_dist(jl.pose.position, ctrl_origin));
            }
        }
        if (min_d < 1e8f) {
            if (!prev_suppressed) {
                new_suppressed = (min_d < scfg.on_m);
            } else {
                new_suppressed = (min_d <= scfg.off_m);
            }
        }
    }

    // Fence against pause/resume/destroy that occurred while locate was in flight.
    bool still_valid_gen = false;
    bool state_changed = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() &&
            sit->second.obj_id == session_obj_id &&
            !sit->second.retiring &&
            sit->second.simultaneous_resumed &&
            sit->second.suppress_gen == snap_suppress_gen) {
            still_valid_gen = true;
            if (sit->second.held_suppressed[side] != new_suppressed) {
                sit->second.held_suppressed[side] = new_suppressed;
                state_changed = true;
            }
        }
    }
    if (!still_valid_gen) {
        return res;
    }
    if (state_changed) {
        MM_LOGI("Multimodal held-controller suppression side=%s -> %s",
                side == 0 ? "LEFT" : "RIGHT", new_suppressed ? "SUPPRESSED" : "ACTIVE");
    }

    if (new_suppressed) {
        locations->isActive = XR_FALSE;
        if (locations->jointLocations) {
            for (uint32_t j = 0; j < locations->jointCount; ++j) {
                locations->jointLocations[j].locationFlags = 0;
            }
        }
        for (auto* node = reinterpret_cast<XrBaseOutStructure*>(locations->next);
             node != nullptr;
             node = node->next) {
            if (node->type == XR_TYPE_HAND_JOINT_VELOCITIES_EXT) {
                auto* vel = reinterpret_cast<XrHandJointVelocitiesEXT*>(node);
                if (vel->jointVelocities) {
                    for (uint32_t j = 0; j < vel->jointCount; ++j) {
                        vel->jointVelocities[j].velocityFlags = 0;
                    }
                }
            } else if (node->type == XR_TYPE_HAND_TRACKING_AIM_STATE_FB) {
                auto* aim = reinterpret_cast<XrHandTrackingAimStateFB*>(node);
                aim->status = 0;
                aim->pinchStrengthIndex = 0.0f;
                aim->pinchStrengthMiddle = 0.0f;
                aim->pinchStrengthRing = 0.0f;
                aim->pinchStrengthLittle = 0.0f;
            }
        }
    }
    return res;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrResumeSimultaneousHandsAndControllersTrackingMETA(
    XrSession                                                      session,
    const XrSimultaneousHandsAndControllersTrackingResumeInfoMETA* resumeInfo) {
    if (!resumeInfo || resumeInfo->type != XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_RESUME_INFO_META) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    std::lock_guard<std::mutex> slk(G().ht_switch_mu);

    XrInstance inst = XR_NULL_HANDLE;
    PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA pfn_native = nullptr;
    PFN_xrSetAppHandTrackingEnabledPico pfn_set_app_ht = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit == G().sessions.end() || sit->second.retiring) {
            return XR_ERROR_HANDLE_INVALID;
        }
        inst = sit->second.instance;
        auto iit = G().instances.find(inst);
        if (iit == G().instances.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        if (!iit->second.multimodal_enabled) {
            return XR_ERROR_FUNCTION_UNSUPPORTED;
        }
        if (iit->second.native_meta_passthrough) {
            pfn_native = iit->second.pfn_native_resume_mm;
            if (!pfn_native) return XR_ERROR_FUNCTION_UNSUPPORTED;
        } else {
            if (!iit->second.multimodal_supported || !iit->second.pfn_set_app_ht) {
                return XR_ERROR_FEATURE_UNSUPPORTED;
            }
            if (sit->second.simultaneous_resumed) {
                return XR_SUCCESS;
            }
            pfn_set_app_ht = iit->second.pfn_set_app_ht;
        }
    }

    if (pfn_native) {
        return pfn_native(session, resumeInfo);
    }

    const XrResult r = pfn_set_app_ht(inst, XR_TRUE);
    if (!XR_SUCCEEDED(r)) {
        MM_LOGE("xrResumeSimultaneousHandsAndControllersTrackingMETA: SetAppHandTrackingEnabled(TRUE) failed (%d)", r);
        return XR_ERROR_RUNTIME_FAILURE;
    }

    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && !sit->second.retiring && !sit->second.simultaneous_resumed) {
            sit->second.simultaneous_resumed = true;
            ++sit->second.suppress_gen;
            sit->second.held_suppressed[0] = false;
            sit->second.held_suppressed[1] = false;
            ++G().active_simultaneous_count;
        }
    }
    MM_LOGI("xrResumeSimultaneousHandsAndControllersTrackingMETA: RESUMED (session=0x%llx)",
            static_cast<unsigned long long>(session));
    return XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrPauseSimultaneousHandsAndControllersTrackingMETA(
    XrSession                                                     session,
    const XrSimultaneousHandsAndControllersTrackingPauseInfoMETA* pauseInfo) {
    if (!pauseInfo || pauseInfo->type != XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_PAUSE_INFO_META) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    std::lock_guard<std::mutex> slk(G().ht_switch_mu);

    XrInstance inst = XR_NULL_HANDLE;
    PFN_xrPauseSimultaneousHandsAndControllersTrackingMETA pfn_native = nullptr;
    PFN_xrSetAppHandTrackingEnabledPico pfn_set_app_ht = nullptr;
    PFN_xrGetActiveInputDeviceTypePico pfn_get_active = nullptr;
    bool will_drop_to_zero = false;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit == G().sessions.end() || sit->second.retiring) {
            return XR_ERROR_HANDLE_INVALID;
        }
        inst = sit->second.instance;
        auto iit = G().instances.find(inst);
        if (iit == G().instances.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        if (!iit->second.multimodal_enabled) {
            return XR_ERROR_FUNCTION_UNSUPPORTED;
        }
        if (iit->second.native_meta_passthrough) {
            pfn_native = iit->second.pfn_native_pause_mm;
            if (!pfn_native) return XR_ERROR_FUNCTION_UNSUPPORTED;
        } else {
            if (!iit->second.multimodal_supported) {
                return XR_ERROR_FEATURE_UNSUPPORTED;
            }
            if (!sit->second.simultaneous_resumed) {
                return XR_SUCCESS;
            }
            will_drop_to_zero = (G().active_simultaneous_count <= 1);
            pfn_set_app_ht = iit->second.pfn_set_app_ht;
            pfn_get_active = iit->second.pfn_get_active_input;
        }
    }

    if (pfn_native) {
        return pfn_native(session, pauseInfo);
    }

    bool stopped_hw = false;
    if (will_drop_to_zero && pfn_set_app_ht && is_controller_primary_input(inst, pfn_get_active)) {
        const XrResult r = pfn_set_app_ht(inst, XR_FALSE);
        if (!XR_SUCCEEDED(r)) {
            MM_LOGE("xrPauseSimultaneousHandsAndControllersTrackingMETA: SetAppHandTrackingEnabled(FALSE) failed (%d)", r);
            return XR_ERROR_RUNTIME_FAILURE;
        }
        stopped_hw = true;
    }

    {
        std::lock_guard<std::mutex> lk(G().mu);
        auto sit = G().sessions.find(session);
        if (sit != G().sessions.end() && sit->second.simultaneous_resumed) {
            sit->second.simultaneous_resumed = false;
            ++sit->second.suppress_gen;
            sit->second.held_suppressed[0] = false;
            sit->second.held_suppressed[1] = false;
            if (G().active_simultaneous_count > 0) {
                --G().active_simultaneous_count;
            }
        }
    }

    if (stopped_hw) {
        MM_LOGI("xrPauseSimultaneousHandsAndControllersTrackingMETA: PAUSED & stopped controller-mode hand tracking");
    } else {
        MM_LOGI("xrPauseSimultaneousHandsAndControllersTrackingMETA: PAUSED (primary hand tracking preserved or refcount > 0)");
    }
    return XR_SUCCESS;
}

} // namespace

void set_real_gipa(PFN_xrGetInstanceProcAddr real_gipa) {
    std::lock_guard<std::mutex> lk(G().mu);
    G().real_gipa = real_gipa;
}

void reset_layer_state_for_test() {
    std::lock_guard<std::mutex> slk(G().ht_switch_mu);
    std::lock_guard<std::mutex> lk(G().mu);
    G().real_gipa = nullptr;
    G().next_obj_id = 1;
    G().active_simultaneous_count = 0;
    G().instances.clear();
    G().sessions.clear();
    G().spaces.clear();
    G().action_sets.clear();
    G().actions.clear();
    G().hand_trackers.clear();
    G().test_cfg = {};
}

void set_test_config_overrides(const TestConfigOverrides& cfg) {
    std::lock_guard<std::mutex> lk(G().mu);
    G().test_cfg = cfg;
}

XRAPI_ATTR XrResult XRAPI_CALL mm_xrGetInstanceProcAddr(
    XrInstance          instance,
    const char*         name,
    PFN_xrVoidFunction* function) {
    if (!function) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    *function = nullptr;
    if (!name) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    if (std::strcmp(name, "xrGetInstanceProcAddr") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrGetInstanceProcAddr);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrEnumerateInstanceExtensionProperties") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrEnumerateInstanceExtensionProperties);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrCreateInstance") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateInstance);
        return XR_SUCCESS;
    }

    if (std::strcmp(name, "xrResumeSimultaneousHandsAndControllersTrackingMETA") == 0 ||
        std::strcmp(name, "xrPauseSimultaneousHandsAndControllersTrackingMETA") == 0) {
        if (instance == XR_NULL_HANDLE) {
            return XR_ERROR_HANDLE_INVALID;
        }
        bool mm_enabled = false;
        bool native_pt = false;
        PFN_xrVoidFunction native_fn = nullptr;
        {
            std::lock_guard<std::mutex> lk(G().mu);
            auto it = G().instances.find(instance);
            if (it == G().instances.end()) {
                return XR_ERROR_HANDLE_INVALID;
            }
            mm_enabled = it->second.multimodal_enabled;
            native_pt = it->second.native_meta_passthrough;
            if (native_pt) {
                native_fn = (std::strcmp(name, "xrResumeSimultaneousHandsAndControllersTrackingMETA") == 0)
                    ? reinterpret_cast<PFN_xrVoidFunction>(it->second.pfn_native_resume_mm)
                    : reinterpret_cast<PFN_xrVoidFunction>(it->second.pfn_native_pause_mm);
            }
        }
        if (!mm_enabled) {
            return XR_ERROR_FUNCTION_UNSUPPORTED;
        }
        if (native_pt) {
            if (!native_fn) return XR_ERROR_FUNCTION_UNSUPPORTED;
            *function = native_fn;
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrResumeSimultaneousHandsAndControllersTrackingMETA") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrResumeSimultaneousHandsAndControllersTrackingMETA);
        } else {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrPauseSimultaneousHandsAndControllersTrackingMETA);
        }
        return XR_SUCCESS;
    }

    if (instance != XR_NULL_HANDLE &&
        (std::strcmp(name, "xrSetAppHandTrackingEnabledPico") == 0 ||
         std::strcmp(name, "xrGetActiveInputDeviceTypePico") == 0)) {
        bool allow_private = true;
        {
            std::lock_guard<std::mutex> lk(G().mu);
            auto it = G().instances.find(instance);
            if (it != G().instances.end() && it->second.multimodal_enabled &&
                !it->second.native_meta_passthrough && !it->second.app_requested_pico_ctrl_ext) {
                allow_private = false;
            }
        }
        if (!allow_private) {
            return XR_ERROR_FUNCTION_UNSUPPORTED;
        }
    }

    PFN_xrGetInstanceProcAddr gipa = nullptr;
    {
        std::lock_guard<std::mutex> lk(G().mu);
        gipa = G().real_gipa;
    }
    if (!gipa) {
        return XR_ERROR_RUNTIME_FAILURE;
    }

    PFN_xrVoidFunction real_fn = nullptr;
    const XrResult r = gipa(instance, name, &real_fn);
    if (!XR_SUCCEEDED(r) || real_fn == nullptr) {
        return r;
    }

    if (instance != XR_NULL_HANDLE) {
        if (std::strcmp(name, "xrDestroyInstance") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrDestroyInstance);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrGetSystemProperties") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrGetSystemProperties);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrCreateSession") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateSession);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrDestroySession") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrDestroySession);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrPollEvent") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrPollEvent);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrCreateActionSet") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateActionSet);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrDestroyActionSet") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrDestroyActionSet);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrCreateAction") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateAction);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrDestroyAction") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrDestroyAction);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrSuggestInteractionProfileBindings") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrSuggestInteractionProfileBindings);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrCreateReferenceSpace") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateReferenceSpace);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrCreateActionSpace") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateActionSpace);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrDestroySpace") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrDestroySpace);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrCreateHandTrackerEXT") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrCreateHandTrackerEXT);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrDestroyHandTrackerEXT") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrDestroyHandTrackerEXT);
            return XR_SUCCESS;
        }
        if (std::strcmp(name, "xrLocateHandJointsEXT") == 0) {
            *function = reinterpret_cast<PFN_xrVoidFunction>(&mm_xrLocateHandJointsEXT);
            return XR_SUCCESS;
        }
    }

    *function = real_fn;
    return XR_SUCCESS;
}

} // namespace pico_mm_xr
