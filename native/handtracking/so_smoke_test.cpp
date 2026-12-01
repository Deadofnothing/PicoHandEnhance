// On-device ABI smoke-test binary for drop-in `libHandTracking.so` on PICO 4 Pro.
// Mirrors libpvrtrackingservice.so's exact dlopen/dlsym/callback/frame feeding lifecycle
// plus optional mid-stream Quest <-> Stock hot-switch verification.

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pico_handtracking_abi.h"

namespace {

using FnInit       = int (*)();
using FnShutdown   = int (*)();
using FnInput      = int (*)(std::vector<pvr::alg_frame_item_t>&, algo_result_t&, algo_result_t&, six_dof_t&, int64_t&);
using FnRegCb      = bool (*)(HandStateCallback);
using FnSetParam   = int (*)(const std::string&, void*);
using FnGetNewAxis = int (*)(SkeletonType*, HandState*, six_dof_t*, int, six_dof_t*);

int64_t qtimer_now_ns() {
#if defined(__aarch64__)
    uint64_t cnt = 0;
    uint64_t freq = 0;
    asm volatile("mrs %0, cntvct_el0" : "=r"(cnt));
    asm volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq > 0) {
        const unsigned __int128 ns = (static_cast<unsigned __int128>(cnt) * 1000000000ULL) / freq;
        return static_cast<int64_t>(ns);
    }
#endif
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

bool pose_is_finite(const Posef& p) {
    return std::isfinite(p.Orientation.x) && std::isfinite(p.Orientation.y) &&
           std::isfinite(p.Orientation.z) && std::isfinite(p.Orientation.w) &&
           std::isfinite(p.Position.x) && std::isfinite(p.Position.y) &&
           std::isfinite(p.Position.z);
}

struct CallbackStats {
    std::mutex mu;
    std::atomic<uint64_t> left_count{0};
    std::atomic<uint64_t> right_count{0};
    std::atomic<uint64_t> bad_timestamp{0};
    std::atomic<uint64_t> non_finite{0};
    std::atomic<uint64_t> bad_quat_norm{0};
    HandState last_left{};
    bool has_left = false;
};

CallbackStats g_stats;

void on_hand_state(SkeletonType& type, HandState& st) {
    if (type == SkeletonType::HandLeft) {
        g_stats.left_count.fetch_add(1, std::memory_order_relaxed);
    } else if (type == SkeletonType::HandRight) {
        g_stats.right_count.fetch_add(1, std::memory_order_relaxed);
    }

    if (st.OutputTimeStamp < st.SampleTimeStamp) {
        g_stats.bad_timestamp.fetch_add(1, std::memory_order_relaxed);
    }

    bool ok_finite = pose_is_finite(st.RootPose.pose) && pose_is_finite(st.PointerPose) &&
                     pose_is_finite(st.AimPoseOpenxr) && pose_is_finite(st.PokePoseOpenxr) &&
                     pose_is_finite(st.GripPoseOpenxr) && pose_is_finite(st.GripSurfacePoseOpenxr);
    for (size_t j = 0; j < kHandJointCount; ++j) {
        ok_finite = ok_finite && pose_is_finite(st.BonePose[j].pose);
    }
    if (!ok_finite) {
        g_stats.non_finite.fetch_add(1, std::memory_order_relaxed);
    }

    if ((st.Status & HandStatusBits::kHandTracked) != 0) {
        for (size_t j = 0; j < kHandJointCount; ++j) {
            const auto& q = st.BonePose[j].pose.Orientation;
            const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            if (!std::isfinite(n) || std::fabs(n - 1.0f) > 1e-3f) {
                g_stats.bad_quat_norm.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    if (type == SkeletonType::HandLeft) {
        std::lock_guard<std::mutex> lk(g_stats.mu);
        g_stats.last_left = st;
        g_stats.has_left = true;
    }
}

bool write_mode_file(const std::string& path, const char* val) {
    const std::string tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    std::string line = std::string(val) + "\n";
    const ssize_t n = ::write(fd, line.data(), line.size());
    const int crc = ::close(fd);
    if (n != static_cast<ssize_t>(line.size()) || crc != 0) {
        (void)::unlink(tmp.c_str());
        return false;
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        (void)::unlink(tmp.c_str());
        return false;
    }
    return true;
}

std::string read_self_starttime() {
    const int fd = ::open("/proc/self/stat", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[4096] = {};
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return {};
    buf[n] = '\0';
    const char* rparen = std::strrchr(buf, ')');
    if (!rparen) return {};
    const char* p = rparen + 1;
    for (int field = 3; field <= 22; ++field) {
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0') return {};
        const char* start = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') ++p;
        if (field == 22) return std::string(start, static_cast<size_t>(p - start));
    }
    return {};
}

struct RuntimeStatus {
    bool valid = false;
    std::string active;
    uint64_t switch_gen = 0;
};

RuntimeStatus read_own_runtime_status(const std::string& cache_dir,
                                      const std::string& expected_pid,
                                      const std::string& expected_start) {
    RuntimeStatus st{};
    std::ifstream ifs(cache_dir + "/runtime_status.txt");
    if (!ifs.is_open()) return st;
    std::string pid;
    std::string start_time;
    std::string line;
    while (std::getline(ifs, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.rfind("active=", 0) == 0) st.active = line.substr(7);
        else if (line.rfind("pid=", 0) == 0) pid = line.substr(4);
        else if (line.rfind("start_time=", 0) == 0) start_time = line.substr(11);
        else if (line.rfind("switch_gen=", 0) == 0) st.switch_gen = std::strtoull(line.substr(11).c_str(), nullptr, 10);
    }
    if (pid == expected_pid && !expected_start.empty() && start_time == expected_start && !st.active.empty()) {
        st.valid = true;
    }
    return st;
}

void print_usage(const char* prog) {
    std::fprintf(stderr,
        "Usage: %s --so <path/to/libHandTracking.so> [--frames N] [--orig-so <path>] "
        "[--test-hotswitch] [--model-dir <dir>] [--cache-dir <dir>]\n",
        prog);
}

} // namespace

int main(int argc, char** argv) {
    std::string so_path;
    std::string orig_so_path;
    std::string model_dir;
    std::string cache_dir;
    int num_frames = 20;
    bool test_hotswitch = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Missing value for %s\n", flag);
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--so") {
            so_path = need("--so");
        } else if (a == "--orig-so") {
            orig_so_path = need("--orig-so");
        } else if (a == "--model-dir") {
            model_dir = need("--model-dir");
        } else if (a == "--cache-dir") {
            cache_dir = need("--cache-dir");
        } else if (a == "--frames") {
            num_frames = std::max(1, std::atoi(need("--frames")));
        } else if (a == "--test-hotswitch") {
            test_hotswitch = true;
        } else if (a == "--help" || a == "-h") {
            print_usage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "Unknown flag: %s\n", a.c_str());
            print_usage(argv[0]);
            return 2;
        }
    }

    if (so_path.empty()) {
        print_usage(argv[0]);
        return 2;
    }

    char tmp_tmpl[] = "/data/local/tmp/so_smoke_XXXXXX";
    const char* priv_tmp = ::mkdtemp(tmp_tmpl);
    if (!priv_tmp) {
        std::fprintf(stderr, "FAIL: mkdtemp failed\n");
        return 1;
    }
    (void)::chmod(priv_tmp, 0700);
    const std::string priv_dir(priv_tmp);

    if (cache_dir.empty()) {
        cache_dir = priv_dir + "/cache";
        if (::mkdir(cache_dir.c_str(), 0700) != 0) {
            std::fprintf(stderr, "FAIL: mkdir(%s) failed\n", cache_dir.c_str());
            return 1;
        }
    }

    if (!orig_so_path.empty()) {
        setenv("QUEST_HAND_ORIG_SO", orig_so_path.c_str(), 1);
    }
    if (!model_dir.empty()) {
        setenv("QUEST_HAND_MODEL_DIR", model_dir.c_str(), 1);
    }
    setenv("QUEST_HAND_CACHE_DIR", cache_dir.c_str(), 1);

    std::string mode_file;
    if (test_hotswitch) {
        mode_file = priv_dir + "/mode.txt";
        if (!write_mode_file(mode_file, "1")) {
            std::fprintf(stderr, "FAIL: write_mode_file(%s) failed\n", mode_file.c_str());
            return 1;
        }
        setenv("QUEST_HAND_MODE_FILE", mode_file.c_str(), 1);
    }

    std::printf("=== libHandTracking.so On-Device ABI Smoke Test ===\n");
    std::printf("  so=%s frames=%d hotswitch=%d orig_so=%s\n",
                so_path.c_str(), num_frames, test_hotswitch ? 1 : 0,
                orig_so_path.empty() ? "(default)" : orig_so_path.c_str());

    void* handle = dlopen(so_path.c_str(), RTLD_NOW);
    if (!handle) {
        std::fprintf(stderr, "FAIL: dlopen(%s) failed: %s\n", so_path.c_str(), dlerror());
        return 1;
    }

    auto resolve = [&](const char* sym) -> void* {
        void* p = dlsym(handle, sym);
        if (!p) {
            std::fprintf(stderr, "FAIL: missing required symbol '%s'\n", sym);
        }
        return p;
    };

    auto fn_init       = reinterpret_cast<FnInit>(resolve("initializeHandTrackingProcess"));
    auto fn_shutdown   = reinterpret_cast<FnShutdown>(resolve("shutdownHandTrackingProcess"));
    auto fn_input      = reinterpret_cast<FnInput>(resolve("inputImageForHandTrackingProcess"));
    auto fn_reg_cb     = reinterpret_cast<FnRegCb>(resolve("handStateCallbackRegister"));
    auto fn_set_param  = reinterpret_cast<FnSetParam>(resolve("setParam"));
    auto fn_get_axis   = reinterpret_cast<FnGetNewAxis>(resolve("getHandStateNewAxis"));

    if (!fn_init || !fn_shutdown || !fn_input || !fn_reg_cb || !fn_set_param || !fn_get_axis) {
        return 1;
    }
    std::printf("  [PASS] All 6 extern \"C\" symbols resolved via dlsym\n");

    if (fn_init() != 0) {
        std::fprintf(stderr, "FAIL: initializeHandTrackingProcess() returned non-zero\n");
        return 1;
    }
    std::printf("  [PASS] initializeHandTrackingProcess() == 0\n");

    if (!fn_reg_cb(&on_hand_state)) {
        std::fprintf(stderr, "FAIL: handStateCallbackRegister() returned false\n");
        fn_shutdown();
        return 1;
    }
    std::printf("  [PASS] handStateCallbackRegister() == true\n");

    int hf = 1;
    const std::string hf_key = "high_frequency";
    if (fn_set_param(hf_key, &hf) != 0) {
        std::fprintf(stderr, "FAIL: setParam(\"high_frequency\", &1) returned non-zero\n");
        fn_shutdown();
        return 1;
    }
    std::printf("  [PASS] setParam(\"high_frequency\", &1) == 0\n");

    // Allocate 4x 640x480 synthetic grayscale frames.
    std::vector<uint8_t> img_buf(4 * pvr::kCameraFrameBytes);
    uint32_t rng = 0x2468ACE1u;
    for (size_t i = 0; i < img_buf.size(); ++i) {
        rng = rng * 1664525u + 1013904223u;
        img_buf[i] = static_cast<uint8_t>(rng >> 24);
    }

    static constexpr uint8_t kCamIds[4] = {
        pvr::kCameraIdUpperLeft,
        pvr::kCameraIdUpperRight,
        pvr::kCameraIdLowerRight,
        pvr::kCameraIdLowerLeft,
    };

    auto feed_batch = [&](int count, int64_t& frame_num, double* max_call_ms = nullptr) {
        std::vector<pvr::alg_frame_item_t> frames(4);
        algo_result_t prev_pose{};
        algo_result_t next_pose{};
        six_dof_t pose_offset{};
        pose_offset.rw = 1.0;
        int64_t unused_flag = 0;
        double max_ms = 0.0;

        for (int f = 0; f < count; ++f) {
            const int64_t now_ns = qtimer_now_ns();
            const int64_t qtime = now_ns - 5000000LL; // 5 ms prior to now (realistic exposure-to-enqueue latency)

            prev_pose.timestamp = qtime - 4000000LL;
            prev_pose.type = 1;
            prev_pose.rw = 1.0;
            prev_pose.rx = prev_pose.ry = prev_pose.rz = 0.0;
            prev_pose.x = prev_pose.y = prev_pose.z = 0.0;

            next_pose = prev_pose;
            next_pose.timestamp = qtime + 4000000LL;

            for (uint32_t c = 0; c < 4; ++c) {
                std::memset(&frames[c], 0, sizeof(pvr::alg_frame_item_t));
                frames[c].camera_id = kCamIds[c];
                frames[c].width = pvr::kCameraWidth;
                frames[c].height = pvr::kCameraHeight;
                frames[c].format = pvr::kCameraFormatGray8;
                frames[c].timestamp = qtime;
                frames[c].qtime = qtime;
                frames[c].frame_num = frame_num;
                frames[c].size = pvr::kCameraFrameBytes;
                frames[c].data = img_buf.data() + c * pvr::kCameraFrameBytes;
            }
            const auto t0 = std::chrono::steady_clock::now();
            fn_input(frames, prev_pose, next_pose, pose_offset, unused_flag);
            const double call_ms = std::chrono::duration<double, std::milli>(
                                       std::chrono::steady_clock::now() - t0)
                                       .count();
            if (call_ms > max_ms) max_ms = call_ms;
            ++frame_num;
            std::this_thread::sleep_for(std::chrono::milliseconds(17));
        }
        if (max_call_ms) *max_call_ms = max_ms;
    };

    int64_t frame_num = 1;
    feed_batch(num_frames, frame_num);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    const uint64_t l1 = g_stats.left_count.load();
    const uint64_t r1 = g_stats.right_count.load();
    std::printf("  [INFO] Phase 1 (Quest): callbacks L=%llu R=%llu bad_ts=%llu non_finite=%llu bad_qnorm=%llu\n",
                static_cast<unsigned long long>(l1),
                static_cast<unsigned long long>(r1),
                static_cast<unsigned long long>(g_stats.bad_timestamp.load()),
                static_cast<unsigned long long>(g_stats.non_finite.load()),
                static_cast<unsigned long long>(g_stats.bad_quat_norm.load()));

    bool ok = (l1 > 0 && r1 > 0 &&
               g_stats.bad_timestamp.load() == 0 &&
               g_stats.non_finite.load() == 0 &&
               g_stats.bad_quat_norm.load() == 0);

    // Verify getHandStateNewAxis transforms cleanly without NaN/Inf.
    {
        HandState test_st{};
        {
            std::lock_guard<std::mutex> lk(g_stats.mu);
            test_st = g_stats.last_left;
        }
        SkeletonType sk = SkeletonType::HandLeft;
        six_dof_t po{};
        po.rw = 1.0; po.x = 0.1; po.y = -0.2; po.z = 0.3;
        six_dof_t oo{};
        oo.rw = 1.0; oo.x = 0.05; oo.y = 0.0; oo.z = -0.05;
        const int rc_axis = fn_get_axis(&sk, &test_st, &po, 1, &oo);
        bool axis_ok = (rc_axis == 0) && pose_is_finite(test_st.RootPose.pose) && pose_is_finite(test_st.PointerPose);
        for (size_t j = 0; j < kHandJointCount; ++j) {
            axis_ok = axis_ok && pose_is_finite(test_st.BonePose[j].pose);
        }
        std::printf("  [%s] getHandStateNewAxis() rc=%d finite=%d\n",
                    axis_ok ? "PASS" : "FAIL", rc_axis, axis_ok ? 1 : 0);
        if (!axis_ok) ok = false;
    }

    const std::string self_pid = std::to_string(static_cast<long>(::getpid()));
    const std::string self_start = read_self_starttime();
    auto read_status = [&]() -> RuntimeStatus {
        return read_own_runtime_status(cache_dir, self_pid, self_start);
    };

    const RuntimeStatus st1 = read_status();
    std::printf("  [INFO] Phase 1 active backend: '%s' (valid=%d gen=%llu)\n",
                st1.active.c_str(), st1.valid ? 1 : 0, static_cast<unsigned long long>(st1.switch_gen));
    if (!st1.valid || st1.active != "QUEST") {
        std::fprintf(stderr, "FAIL: Phase 1 expected valid own runtime_status with active=QUEST, got valid=%d active='%s'\n",
                     st1.valid ? 1 : 0, st1.active.c_str());
        ok = false;
    }

    if (test_hotswitch) {
        std::printf("  [INFO] Hot-switch Phase 2: switching QUEST -> STOCK via %s (async Stock init)\n",
                    mode_file.c_str());
        if (!write_mode_file(mode_file, "0")) {
            std::fprintf(stderr, "FAIL: Phase 2 write_mode_file failed\n");
            ok = false;
        }
        double max_switch_input_ms = 0.0;
        RuntimeStatus st2{};
        const auto t_sw0 = std::chrono::steady_clock::now();
        // Keep feeding frames non-blockingly while Stock initializes asynchronously (up to ~8.5 s).
        for (int round = 0; round < 50; ++round) {
            double round_max_ms = 0.0;
            feed_batch(10, frame_num, &round_max_ms);
            if (round_max_ms > max_switch_input_ms) max_switch_input_ms = round_max_ms;
            st2 = read_status();
            if (st2.valid && st2.active == "STOCK" && st2.switch_gen > st1.switch_gen) break;
        }
        const double sw_elapsed_ms = std::chrono::duration<double, std::milli>(
                                         std::chrono::steady_clock::now() - t_sw0)
                                         .count();
        const uint64_t before_stock_l = g_stats.left_count.load();
        const uint64_t before_stock_r = g_stats.right_count.load();
        feed_batch(15, frame_num);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const uint64_t after_stock_l = g_stats.left_count.load();
        const uint64_t after_stock_r = g_stats.right_count.load();
        st2 = read_status();
        std::printf("  [INFO] Phase 2 (Stock): active='%s' gen=%llu delta_L=%llu delta_R=%llu switch_ms=%.1f max_input_ms=%.2f\n",
                    st2.active.c_str(),
                    static_cast<unsigned long long>(st2.switch_gen),
                    static_cast<unsigned long long>(after_stock_l - before_stock_l),
                    static_cast<unsigned long long>(after_stock_r - before_stock_r),
                    sw_elapsed_ms,
                    max_switch_input_ms);
        if (!st2.valid || st2.active != "STOCK" || st2.switch_gen <= st1.switch_gen ||
            after_stock_l <= before_stock_l || after_stock_r <= before_stock_r) {
            std::fprintf(stderr, "FAIL: Stock backend did not activate or emit L+R callbacks\n");
            ok = false;
        }

        std::printf("  [INFO] Hot-switch Phase 3: switching STOCK -> QUEST via %s\n", mode_file.c_str());
        if (!write_mode_file(mode_file, "1")) {
            std::fprintf(stderr, "FAIL: Phase 3 write_mode_file failed\n");
            ok = false;
        }
        RuntimeStatus st3{};
        for (int round = 0; round < 20; ++round) {
            feed_batch(3, frame_num);
            st3 = read_status();
            if (st3.valid && st3.active == "QUEST" && st3.switch_gen > st2.switch_gen) break;
        }
        const uint64_t before_q2_l = g_stats.left_count.load();
        const uint64_t before_q2_r = g_stats.right_count.load();
        feed_batch(15, frame_num);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const uint64_t after_q2_l = g_stats.left_count.load();
        const uint64_t after_q2_r = g_stats.right_count.load();
        st3 = read_status();
        std::printf("  [INFO] Phase 3 (Quest resumed): active='%s' gen=%llu delta_L=%llu delta_R=%llu\n",
                    st3.active.c_str(),
                    static_cast<unsigned long long>(st3.switch_gen),
                    static_cast<unsigned long long>(after_q2_l - before_q2_l),
                    static_cast<unsigned long long>(after_q2_r - before_q2_r));
        if (!st3.valid || st3.active != "QUEST" || st3.switch_gen <= st2.switch_gen ||
            after_q2_l <= before_q2_l || after_q2_r <= before_q2_r) {
            std::fprintf(stderr, "FAIL: Quest did not resume cleanly after hot-switch back\n");
            ok = false;
        }

        // Phase 4: Rapid hot-switch stress (12 rapid toggles QUEST <-> STOCK at 2-frame & 5-frame bursts)
        std::printf("  [INFO] Hot-switch Phase 4: rapid toggle stress (12 switches)...\n");
        double rapid_max_ms = 0.0;
        for (int s = 0; s < 12; ++s) {
            const bool to_stock = (s % 2 == 0);
            if (!write_mode_file(mode_file, to_stock ? "0" : "1")) {
                std::fprintf(stderr, "FAIL: Phase 4 write_mode_file failed at s=%d\n", s);
                ok = false;
                break;
            }
            double burst_max = 0.0;
            feed_batch((s < 6) ? 2 : 5, frame_num, &burst_max);
            if (burst_max > rapid_max_ms) rapid_max_ms = burst_max;
        }
        // Final settle on QUEST (s=11 ended on QUEST) and verify L+R callbacks flow AFTER switch confirms.
        RuntimeStatus st4q{};
        for (int round = 0; round < 20; ++round) {
            feed_batch(3, frame_num);
            st4q = read_status();
            if (st4q.valid && st4q.active == "QUEST" && st4q.switch_gen > st3.switch_gen) break;
        }
        const uint64_t before_final_ql = g_stats.left_count.load();
        const uint64_t before_final_qr = g_stats.right_count.load();
        feed_batch(12, frame_num);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        const uint64_t after_final_ql = g_stats.left_count.load();
        const uint64_t after_final_qr = g_stats.right_count.load();
        st4q = read_status();
        // Flip once more to STOCK and verify L+R Stock callbacks flow AFTER switch confirms.
        if (!write_mode_file(mode_file, "0")) {
            std::fprintf(stderr, "FAIL: Phase 4 final write_mode_file failed\n");
            ok = false;
        }
        RuntimeStatus st4s{};
        for (int round = 0; round < 20; ++round) {
            feed_batch(3, frame_num);
            st4s = read_status();
            if (st4s.valid && st4s.active == "STOCK" && st4s.switch_gen > st4q.switch_gen) break;
        }
        const uint64_t before_final_sl = g_stats.left_count.load();
        const uint64_t before_final_sr = g_stats.right_count.load();
        feed_batch(15, frame_num);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const uint64_t after_final_sl = g_stats.left_count.load();
        const uint64_t after_final_sr = g_stats.right_count.load();
        st4s = read_status();
        std::printf("  [INFO] Phase 4 (Rapid stress): max_input_ms=%.2f final_Q=(%s gen=%llu dL=%llu dR=%llu) final_S=(%s gen=%llu dL=%llu dR=%llu)\n",
                    rapid_max_ms,
                    st4q.active.c_str(), static_cast<unsigned long long>(st4q.switch_gen),
                    static_cast<unsigned long long>(after_final_ql - before_final_ql),
                    static_cast<unsigned long long>(after_final_qr - before_final_qr),
                    st4s.active.c_str(), static_cast<unsigned long long>(st4s.switch_gen),
                    static_cast<unsigned long long>(after_final_sl - before_final_sl),
                    static_cast<unsigned long long>(after_final_sr - before_final_sr));
        if (!st4q.valid || st4q.active != "QUEST" || st4q.switch_gen <= st3.switch_gen ||
            after_final_ql <= before_final_ql || after_final_qr <= before_final_qr ||
            !st4s.valid || st4s.active != "STOCK" || st4s.switch_gen <= st4q.switch_gen ||
            after_final_sl <= before_final_sl || after_final_sr <= before_final_sr) {
            std::fprintf(stderr, "FAIL: Rapid hot-switch stress failed!\n");
            ok = false;
        }
        (void)::unlink(mode_file.c_str());
    }

    const int rc_sd = fn_shutdown();
    if (rc_sd != 0) {
        std::fprintf(stderr, "FAIL: shutdownHandTrackingProcess() returned %d\n", rc_sd);
        ok = false;
    } else {
        std::printf("  [PASS] shutdownHandTrackingProcess() == 0\n");
    }

    if (g_stats.bad_timestamp.load() != 0 || g_stats.non_finite.load() != 0 || g_stats.bad_quat_norm.load() != 0) {
        ok = false;
    }

    std::printf("\nRESULT: %s\n", ok ? "ABI SMOKE TEST PASSED!" : "ABI SMOKE TEST FAILED!");
    return ok ? 0 : 1;
}
