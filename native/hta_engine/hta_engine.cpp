#include "hta_engine.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kQhtcMagic = 0x43544851u; // "QHTC"
constexpr uint32_t kQhtcVersion = 1u;

struct QhtcCacheHeader {
    uint32_t magic;
    uint32_t version;
    uint64_t qhta_size;
    uint64_t qhta_fnv64;
    int32_t  runtime_version;
    int32_t  power_level;
    int32_t  prealloc_buf_groups;
    uint32_t payload_size;
};
static_assert(sizeof(QhtcCacheHeader) == 40, "QhtcCacheHeader size mismatch");

uint64_t fnv1a_64(const uint8_t *data, size_t size) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < size; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

double elapsed_ms(Clock::time_point t0, Clock::time_point t1) {
    return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

bool read_file_bytes_fd(int fd, std::vector<uint8_t> &out) {
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        st.st_size > 256LL * 1024LL * 1024LL) {
        return false;
    }
    const uid_t me = ::geteuid();
    if (st.st_uid != me && st.st_uid != 0) {
        return false;
    }
    out.resize(static_cast<size_t>(st.st_size));
    size_t off = 0;
    while (off < out.size()) {
        const ssize_t n = ::read(fd, out.data() + off, out.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) break;
        off += static_cast<size_t>(n);
    }
    if (off != out.size()) return false;
    return true;
}

bool read_file_bytes_at(int dfd, const std::string &name, std::vector<uint8_t> &out) {
    if (dfd < 0 || name.empty() || name.find('/') != std::string::npos) return false;
    const int fd = ::openat(dfd, name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = read_file_bytes_fd(fd, out);
    ::close(fd);
    return ok;
}

bool read_file_bytes(const std::string &path, std::vector<uint8_t> &out) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = read_file_bytes_fd(fd, out);
    ::close(fd);
    return ok;
}

bool write_all_fd(int fd, const uint8_t *data, size_t size) {
    size_t off = 0;
    while (off < size) {
        ssize_t n = ::write(fd, data + off, size - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        off += static_cast<size_t>(n);
    }
    return true;
}

bool write_file_bytes_at(int dfd, const std::string &name, const uint8_t *data, size_t size) {
    if (dfd < 0 || name.empty() || name.find('/') != std::string::npos) return false;
    static std::atomic<uint64_t> tmp_seq{0};
    const long pid = static_cast<long>(::getpid());
    int fd = -1;
    std::string tmp_name;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const uint64_t seq = tmp_seq.fetch_add(1, std::memory_order_relaxed);
        tmp_name = "." + name + ".tmp." + std::to_string(pid) + "." + std::to_string(seq);
        fd = ::openat(dfd, tmp_name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) break;
        if (errno != EEXIST) return false;
    }
    if (fd < 0) return false;

    const bool ok = write_all_fd(fd, data, size) && (::fsync(fd) == 0);
    const int close_rc = ::close(fd);
    if (!ok || close_rc != 0) {
        (void)::unlinkat(dfd, tmp_name.c_str(), 0);
        return false;
    }
    if (::renameat(dfd, tmp_name.c_str(), dfd, name.c_str()) != 0) {
        (void)::unlinkat(dfd, tmp_name.c_str(), 0);
        return false;
    }
    return true;
}

bool write_file_bytes(const std::string &path, const uint8_t *data, size_t size) {
    // Exclusive per-writer temporary file + fsync + atomic rename so concurrent writers never share an inode.
    static std::atomic<uint64_t> tmp_seq{0};
    const long pid = static_cast<long>(::getpid());
    int fd = -1;
    std::string tmp_path;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const uint64_t seq = tmp_seq.fetch_add(1, std::memory_order_relaxed);
        tmp_path = path + ".tmp." + std::to_string(pid) + "." + std::to_string(seq);
        fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) break;
        if (errno != EEXIST) return false;
    }
    if (fd < 0) {
        return false;
    }

    const bool ok = write_all_fd(fd, data, size) && (::fsync(fd) == 0);
    const int close_rc = ::close(fd);
    if (!ok || close_rc != 0) {
        std::remove(tmp_path.c_str());
        return false;
    }
    if (std::rename(tmp_path.c_str(), path.c_str()) != 0) {
        std::remove(tmp_path.c_str());
        return false;
    }
    return true;
}

template <typename T>
bool load_sym(void *handle, const char *name, T &fn_out, std::string *err) {
    void *sym = dlsym(handle, name);
    if (!sym) {
        if (err) {
            *err = std::string("Missing symbol in libhta_hexagon_runtime.so: ") + name;
        }
        return false;
    }
    fn_out = reinterpret_cast<T>(sym);
    return true;
}

// Process-wide mutex-guarded singleton for dlopen + symbol resolution + hexagon_hta_nn_config().
// Transient config() failures are NOT permanently latched so a subsequent lifecycle can retry.
struct GlobalHtaRuntime {
    std::mutex mu;
    void *handle = nullptr;
    pfn_hexagon_hta_nn_version              version = nullptr;
    pfn_hexagon_hta_nn_config               config = nullptr;
    pfn_hexagon_hta_nn_set_debug_level      set_debug_level = nullptr;
    pfn_hexagon_hta_nn_set_config_params    set_config_params = nullptr;
    pfn_hexagon_hta_nn_init                 init = nullptr;
    pfn_hexagon_hta_nn_append_const_node    append_const_node = nullptr;
    pfn_hexagon_hta_nn_append_node          append_node = nullptr;
    pfn_hexagon_hta_nn_prepare              prepare = nullptr;
    pfn_hexagon_hta_nn_execute              execute = nullptr;
    pfn_hexagon_hta_nn_execute_new          execute_new = nullptr;
    pfn_hexagon_hta_nn_serialize_size       serialize_size = nullptr;
    pfn_hexagon_hta_nn_serialize            serialize = nullptr;
    pfn_hexagon_hta_nn_deserialize          deserialize = nullptr;
    pfn_hexagon_hta_nn_get_num_nodes_in_graph get_num_nodes_in_graph = nullptr;
    pfn_hexagon_hta_nn_teardown             teardown = nullptr;
    int32_t runtime_version = 0;
    bool symbols_ready = false;
    bool initialized = false;
};

GlobalHtaRuntime &global_hta_runtime() {
    static GlobalHtaRuntime rt;
    return rt;
}

} /* namespace */

HtaEngine::~HtaEngine() {
    teardown();
}

bool HtaEngine::checked_tensor_byte_size(const QhtaIoTensorDesc &desc,
                                         uint32_t batch_override,
                                         uint32_t &out_bytes) {
    const uint64_t dims[5] = {
        static_cast<uint64_t>(batch_override > 0 ? batch_override : desc.shape[0]),
        static_cast<uint64_t>(desc.shape[1]),
        static_cast<uint64_t>(desc.shape[2]),
        static_cast<uint64_t>(desc.shape[3]),
        static_cast<uint64_t>(desc.elem_size),
    };
    uint64_t prod = 1;
    for (uint64_t d : dims) {
        if (d == 0) return false;
        if (prod > static_cast<uint64_t>(INT32_MAX) / d) return false;
        prod *= d;
    }
    out_bytes = static_cast<uint32_t>(prod);
    return true;
}

uint32_t HtaEngine::tensor_byte_size(const QhtaIoTensorDesc &desc, uint32_t batch_override) {
    uint32_t sz = 0;
    return checked_tensor_byte_size(desc, batch_override, sz) ? sz : 0u;
}

bool HtaEngine::load_symbols(const std::string &lib_path, std::string *err) {
    GlobalHtaRuntime &rt = global_hta_runtime();
    std::lock_guard<std::mutex> lk(rt.mu);

    if (!rt.symbols_ready) {
        // Load via Android's official SP-HAL namespace loader (`libvndksupport.so`) first so
        // `/system` daemons like `pvrtrackingservice` can load `/vendor/lib64/libhta_hexagon_runtime.so`
        // across the isolated `(default)` -> `sphal` linker namespace boundary; fall back to plain dlopen
        // for CLI tools running in `/data/local/tmp`.
        std::string last_err;
        void *tmp_handle = rt.handle;
        if (!tmp_handle) {
            if (void *vndk = dlopen("libvndksupport.so", RTLD_NOW)) {
                using PfnLoadSphal = void *(*)(const char *, int);
                auto load_sphal = reinterpret_cast<PfnLoadSphal>(dlsym(vndk, "android_load_sphal_library"));
                if (load_sphal) {
                    const char *soname = "libhta_hexagon_runtime.so";
                    if (const char *slash = std::strrchr(lib_path.c_str(), '/')) {
                        soname = slash + 1;
                    }
                    tmp_handle = load_sphal(soname, RTLD_NOW);
                    if (!tmp_handle) {
                        const char *dl_err = dlerror();
                        if (dl_err) last_err = dl_err;
                    }
                }
            }
            if (!tmp_handle) {
                tmp_handle = dlopen(lib_path.c_str(), RTLD_NOW);
            }
            if (!tmp_handle) {
                const char *dl_err = dlerror();
                if (err) {
                    *err = std::string("dlopen(") + lib_path + ") failed: " +
                           (dl_err ? dl_err : (last_err.empty() ? "unknown" : last_err));
                }
                return false;
            }
            rt.handle = tmp_handle;
        }

        LoadedApi tmp{};
        tmp.handle = tmp_handle;
        std::string sym_err;
        if (!load_sym(tmp_handle, "hexagon_hta_nn_version", tmp.version, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_config", tmp.config, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_set_debug_level", tmp.set_debug_level, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_set_config_params", tmp.set_config_params, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_init", tmp.init, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_append_const_node", tmp.append_const_node, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_append_node", tmp.append_node, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_prepare", tmp.prepare, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_execute", tmp.execute, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_execute_new", tmp.execute_new, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_serialize_size", tmp.serialize_size, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_serialize", tmp.serialize, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_deserialize", tmp.deserialize, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_get_num_nodes_in_graph", tmp.get_num_nodes_in_graph, &sym_err) ||
            !load_sym(tmp_handle, "hexagon_hta_nn_teardown", tmp.teardown, &sym_err)) {
            if (err) *err = sym_err;
            return false;
        }

        rt.version = tmp.version;
        rt.config = tmp.config;
        rt.set_debug_level = tmp.set_debug_level;
        rt.set_config_params = tmp.set_config_params;
        rt.init = tmp.init;
        rt.append_const_node = tmp.append_const_node;
        rt.append_node = tmp.append_node;
        rt.prepare = tmp.prepare;
        rt.execute = tmp.execute;
        rt.execute_new = tmp.execute_new;
        rt.serialize_size = tmp.serialize_size;
        rt.serialize = tmp.serialize;
        rt.deserialize = tmp.deserialize;
        rt.get_num_nodes_in_graph = tmp.get_num_nodes_in_graph;
        rt.teardown = tmp.teardown;

        int ver = 0;
        rt.version(&ver);
        rt.runtime_version = ver;
        rt.symbols_ready = true;
    }

    if (!rt.initialized) {
        int rc = rt.config();
        if (rc != 0) {
            if (err) *err = "hexagon_hta_nn_config failed with rc=" + std::to_string(rc);
            return false;
        }
        rt.initialized = true;
    }

    api_.handle = rt.handle;
    api_.version = rt.version;
    api_.config = rt.config;
    api_.set_debug_level = rt.set_debug_level;
    api_.set_config_params = rt.set_config_params;
    api_.init = rt.init;
    api_.append_const_node = rt.append_const_node;
    api_.append_node = rt.append_node;
    api_.prepare = rt.prepare;
    api_.execute = rt.execute;
    api_.execute_new = rt.execute_new;
    api_.serialize_size = rt.serialize_size;
    api_.serialize = rt.serialize;
    api_.deserialize = rt.deserialize;
    api_.get_num_nodes_in_graph = rt.get_num_nodes_in_graph;
    api_.teardown = rt.teardown;
    runtime_version_ = rt.runtime_version;
    return true;
}

bool HtaEngine::parse_qhta(const std::string &qhta_path,
                           std::vector<QhtaConstNodeDesc> &consts,
                           std::vector<QhtaOpNodeHeader> &op_headers,
                           std::vector<std::vector<hexagon_nn_input>> &op_inputs,
                           std::vector<std::vector<hexagon_nn_output>> &op_outputs,
                           std::vector<uint8_t> &payload,
                           std::string *err) {
    std::vector<uint8_t> buf;
    if (!read_file_bytes(qhta_path, buf)) {
        if (err) *err = "Failed to read .qhta file: " + qhta_path;
        return false;
    }
    if (buf.size() < sizeof(QhtaHeader)) {
        if (err) *err = "Invalid .qhta file (too small for header)";
        return false;
    }

    size_t pos = 0;
    auto read_raw = [&](void *dst, size_t n) -> bool {
        if (pos + n > buf.size()) return false;
        if (n > 0) std::memcpy(dst, buf.data() + pos, n);
        pos += n;
        return true;
    };

    QhtaHeader hdr{};
    if (!read_raw(&hdr, sizeof(hdr))) {
        if (err) *err = "Failed to read QhtaHeader";
        return false;
    }
    if (hdr.magic != QHTA_MAGIC || hdr.version != QHTA_VERSION) {
        if (err) {
            std::ostringstream oss;
            oss << "Invalid .qhta magic/version: magic=0x" << std::hex << hdr.magic
                << " ver=" << std::dec << hdr.version;
            *err = oss.str();
        }
        return false;
    }

    hdr.name[sizeof(hdr.name) - 1] = '\0';
    model_name_ = hdr.name;

    input_descs_.resize(hdr.num_inputs);
    output_descs_.resize(hdr.num_outputs);
    if (!read_raw(input_descs_.data(), input_descs_.size() * sizeof(QhtaIoTensorDesc)) ||
        !read_raw(output_descs_.data(), output_descs_.size() * sizeof(QhtaIoTensorDesc))) {
        if (err) *err = "Truncated .qhta I/O descriptors";
        return false;
    }
    for (size_t i = 0; i < input_descs_.size(); ++i) {
        uint32_t sz = 0;
        if (!checked_tensor_byte_size(input_descs_[i], 0, sz)) {
            if (err) *err = "Invalid/overflowing .qhta input tensor descriptor";
            return false;
        }
    }
    for (size_t i = 0; i < output_descs_.size(); ++i) {
        uint32_t sz = 0;
        if (!checked_tensor_byte_size(output_descs_[i], 0, sz)) {
            if (err) *err = "Invalid/overflowing .qhta output tensor descriptor";
            return false;
        }
    }
    qhta_size_ = static_cast<uint64_t>(buf.size());
    qhta_hash_ = fnv1a_64(buf.data(), buf.size());

    consts.resize(hdr.num_const_nodes);
    if (!read_raw(consts.data(), consts.size() * sizeof(QhtaConstNodeDesc))) {
        if (err) *err = "Truncated .qhta const descriptors";
        return false;
    }

    op_headers.resize(hdr.num_op_nodes);
    op_inputs.resize(hdr.num_op_nodes);
    op_outputs.resize(hdr.num_op_nodes);
    for (uint32_t i = 0; i < hdr.num_op_nodes; ++i) {
        if (!read_raw(&op_headers[i], sizeof(QhtaOpNodeHeader))) {
            if (err) *err = "Truncated .qhta op header";
            return false;
        }
        const uint32_t nin = op_headers[i].num_inputs;
        const uint32_t nout = op_headers[i].num_outputs;

        op_inputs[i].resize(nin);
        for (uint32_t j = 0; j < nin; ++j) {
            QhtaInputRef ref{};
            if (!read_raw(&ref, sizeof(ref))) {
                if (err) *err = "Truncated .qhta input ref";
                return false;
            }
            op_inputs[i][j].src_id = ref.src_id;
            op_inputs[i][j].output_idx = ref.output_idx;
        }

        op_outputs[i].resize(nout);
        for (uint32_t j = 0; j < nout; ++j) {
            QhtaOutputDesc od{};
            if (!read_raw(&od, sizeof(od))) {
                if (err) *err = "Truncated .qhta output desc";
                return false;
            }
            hexagon_nn_output out{};
            out.rank = od.rank;
            out.max_sizes[0] = od.shape[0];
            out.max_sizes[1] = od.shape[1];
            out.max_sizes[2] = od.shape[2];
            out.max_sizes[3] = od.shape[3];
            out.max_sizes[4] = 0;
            out.max_sizes[5] = 0;
            out.max_sizes[6] = 0;
            out.max_sizes[7] = 0;
            out.elementsize = od.elem_size;
            out.zero_offset = 0;
            out.stepsize = 0.0f;
            op_outputs[i][j] = out;
        }
    }

    if (static_cast<size_t>(hdr.payload_offset) + static_cast<size_t>(hdr.payload_size) > buf.size()) {
        if (err) *err = "Truncated .qhta const payload blob";
        return false;
    }
    payload.assign(buf.begin() + hdr.payload_offset,
                   buf.begin() + hdr.payload_offset + hdr.payload_size);
    return true;
}

bool HtaEngine::load(const std::string &qhta_path,
                     const HtaRuntimeConfig &cfg,
                     HtaLoadStats *stats,
                     std::string *err) {
    teardown();

    HtaLoadStats local_stats{};

    auto t0 = Clock::now();
    if (!load_symbols(cfg.lib_path, err)) {
        return false;
    }
    auto t1 = Clock::now();
    local_stats.dlopen_ms = elapsed_ms(t0, t1);
    local_stats.runtime_version = runtime_version_;

    std::vector<QhtaConstNodeDesc> consts;
    std::vector<QhtaOpNodeHeader> op_headers;
    std::vector<std::vector<hexagon_nn_input>> op_inputs;
    std::vector<std::vector<hexagon_nn_output>> op_outputs;
    std::vector<uint8_t> payload;

    if (!parse_qhta(qhta_path, consts, op_headers, op_inputs, op_outputs, payload, err)) {
        return false;
    }

    int rc = 0;

    /* Fast path: deserialize prepared HTA binary cache (fd-relative when provided, else path fallback). */
    struct CacheCandidate {
        int dfd = -1;
        std::string name;
        std::string label;
    };
    std::vector<CacheCandidate> cache_candidates;
    if (cfg.cache_dir_fd >= 0 && !cfg.cache_filename.empty()) {
        cache_candidates.push_back({cfg.cache_dir_fd, cfg.cache_filename, cfg.cache_filename});
    } else if (!cfg.cache_path.empty()) {
        cache_candidates.push_back({-1, cfg.cache_path, cfg.cache_path});
    }
    if (cfg.fallback_cache_dir_fd >= 0 && !cfg.fallback_cache_filename.empty()) {
        cache_candidates.push_back({cfg.fallback_cache_dir_fd, cfg.fallback_cache_filename, cfg.fallback_cache_filename});
    } else if (!cfg.fallback_cache_path.empty() && cfg.fallback_cache_path != cfg.cache_path) {
        cache_candidates.push_back({-1, cfg.fallback_cache_path, cfg.fallback_cache_path});
    }
    for (const auto &cand : cache_candidates) {
        std::vector<uint8_t> cache_bytes;
        const bool loaded = (cand.dfd >= 0)
            ? read_file_bytes_at(cand.dfd, cand.name, cache_bytes)
            : read_file_bytes(cand.name, cache_bytes);
        if (loaded && cache_bytes.size() > sizeof(QhtcCacheHeader)) {
            QhtcCacheHeader chdr{};
            std::memcpy(&chdr, cache_bytes.data(), sizeof(chdr));
            if (chdr.magic != kQhtcMagic ||
                chdr.version != kQhtcVersion ||
                chdr.qhta_size != qhta_size_ ||
                chdr.qhta_fnv64 != qhta_hash_ ||
                chdr.runtime_version != runtime_version_ ||
                chdr.power_level != cfg.power_level ||
                chdr.prealloc_buf_groups != cfg.prealloc_buf_groups ||
                static_cast<size_t>(chdr.payload_size) + sizeof(QhtcCacheHeader) != cache_bytes.size()) {
                std::fprintf(stderr, "[HtaEngine] INFO: skipping stale/mismatched cache %s\n", cand.label.c_str());
                continue;
            }
            auto td0 = Clock::now();
            hexagon_nn_nn_id id = -1;
            rc = api_.deserialize(cache_bytes.data() + sizeof(QhtcCacheHeader),
                                  chdr.payload_size,
                                  &id);
            auto td1 = Clock::now();
            if (rc == 0 && id >= 0) {
                graph_id_ = id;
                ready_ = true;
                local_stats.loaded_from_cache = true;
                local_stats.prepare_or_deserialize_ms = elapsed_ms(td0, td1);
                local_stats.serialized_bytes = chdr.payload_size;

                // P0-4: Best-effort apply POWER_LEVEL & PREALLOC_BUF_GROUP_COUNT after deserialize
                // (warn only if deserialize already locked them; never fail load).
                if (cfg.power_level >= 0) {
                    int32_t pwr = cfg.power_level;
                    int cfg_rc = api_.set_config_params(graph_id_, HTA_NN_CONFIG_POWER_LEVEL, &pwr, sizeof(pwr));
                    if (cfg_rc != 0) {
                        std::fprintf(stderr, "[HtaEngine] WARN: post-deserialize POWER_LEVEL(%d) returned rc=%d\n",
                                     pwr, cfg_rc);
                    }
                }
                if (cfg.prealloc_buf_groups > 0) {
                    int32_t prealloc = cfg.prealloc_buf_groups;
                    int cfg_rc = api_.set_config_params(
                        graph_id_, HTA_NN_CONFIG_PREALLOC_BUF_GROUP_COUNT, &prealloc, sizeof(prealloc));
                    if (cfg_rc != 0) {
                        std::fprintf(stderr,
                                     "[HtaEngine] WARN: post-deserialize PREALLOC_BUF_GROUP_COUNT(%d) returned rc=%d\n",
                                     prealloc, cfg_rc);
                    }
                }
                if (cfg.debug_level > 0) {
                    api_.set_debug_level(graph_id_, cfg.debug_level);
                }
                if (stats) *stats = local_stats;
                return true;
            }
            /* Cache deserialize failed (e.g. stale/corrupt); try next candidate or fall back to fresh build. */
        }
    }

    auto tb0 = Clock::now();
    hexagon_nn_nn_id id = -1;
    rc = api_.init(&id);
    if (rc != 0) {
        if (err) *err = "hexagon_hta_nn_init failed with rc=" + std::to_string(rc);
        return false;
    }
    graph_id_ = id;

    if (cfg.use_static_nodes) {
        rc = api_.set_config_params(graph_id_, HTA_NN_CONFIG_CREATE_STATIC_NODES, nullptr, 0);
        if (rc != 0) {
            if (err) *err = "set_config_params(CREATE_STATIC_NODES) failed rc=" + std::to_string(rc);
            teardown();
            return false;
        }
    }

    if (cfg.power_level >= 0) {
        int32_t pwr = cfg.power_level;
        rc = api_.set_config_params(graph_id_, HTA_NN_CONFIG_POWER_LEVEL, &pwr, sizeof(pwr));
        if (rc != 0) {
            if (err) *err = "set_config_params(POWER_LEVEL) failed rc=" + std::to_string(rc);
            teardown();
            return false;
        }
    }

    if (cfg.prealloc_buf_groups > 0) {
        int32_t prealloc = cfg.prealloc_buf_groups;
        rc = api_.set_config_params(
            graph_id_, HTA_NN_CONFIG_PREALLOC_BUF_GROUP_COUNT, &prealloc, sizeof(prealloc));
        if (rc != 0) {
            if (err) *err = "set_config_params(PREALLOC_BUF_GROUP_COUNT) failed rc=" + std::to_string(rc);
            teardown();
            return false;
        }
    }

    if (cfg.debug_level > 0) {
        api_.set_debug_level(graph_id_, cfg.debug_level);
    }

    /*
     * Append all const nodes.
     * Note: for zero-length shape-only consts (strides/windows), Meta's
     * libtrackingengines.so passes a valid non-NULL dummy byte pointer with
     * data_len = 0. All payload pointers stay alive until after prepare().
     */
    uint8_t dummy_byte = 0;
    for (const auto &c : consts) {
        if (static_cast<size_t>(c.data_offset) + static_cast<size_t>(c.data_len) > payload.size()) {
            if (err) *err = "Const node out of payload bounds: node_id=" + std::to_string(c.node_id);
            teardown();
            return false;
        }
        const uint8_t *ptr = (c.data_len == 0) ? &dummy_byte : (payload.data() + c.data_offset);
        rc = api_.append_const_node(graph_id_,
                                    c.node_id,
                                    c.shape[0],
                                    c.shape[1],
                                    c.shape[2],
                                    c.shape[3],
                                    ptr,
                                    c.data_len);
        if (rc != 0) {
            if (err) {
                *err = "hexagon_hta_nn_append_const_node failed for node_id=" +
                       std::to_string(c.node_id) + " rc=" + std::to_string(rc);
            }
            teardown();
            return false;
        }
    }

    /*
     * Append all op nodes.
     * Keep op_inputs and op_outputs vectors alive until prepare() finishes.
     */
    for (size_t i = 0; i < op_headers.size(); ++i) {
        const auto &h = op_headers[i];
        const hexagon_nn_input *in_ptr = op_inputs[i].empty() ? nullptr : op_inputs[i].data();
        const hexagon_nn_output *out_ptr = op_outputs[i].empty() ? nullptr : op_outputs[i].data();
        rc = api_.append_node(graph_id_,
                              h.node_id,
                              h.op_id,
                              h.padding,
                              in_ptr,
                              h.num_inputs,
                              out_ptr,
                              h.num_outputs);
        if (rc != 0) {
            if (err) {
                *err = "hexagon_hta_nn_append_node failed for node_id=" +
                       std::to_string(h.node_id) + " op_id=" + std::to_string(h.op_id) +
                       " rc=" + std::to_string(rc);
            }
            teardown();
            return false;
        }
    }
    auto tb1 = Clock::now();
    local_stats.build_ms = elapsed_ms(tb0, tb1);

    auto tp0 = Clock::now();
    rc = api_.prepare(graph_id_);
    auto tp1 = Clock::now();
    local_stats.prepare_or_deserialize_ms = elapsed_ms(tp0, tp1);
    if (rc != 0) {
        if (err) *err = "hexagon_hta_nn_prepare failed with rc=" + std::to_string(rc);
        teardown();
        return false;
    }

    ready_ = true;

    /* Optionally serialize prepared graph to .htacache with keyed QHTC header for fast subsequent startups. */
    const bool have_fd_cache = (cfg.cache_dir_fd >= 0 && !cfg.cache_filename.empty());
    if (have_fd_cache || !cfg.cache_path.empty()) {
        auto ts0 = Clock::now();
        uint32_t ser_size = 0;
        rc = api_.serialize_size(graph_id_, &ser_size);
        if (rc == 0 && ser_size > 0) {
            std::vector<uint8_t> out_buf(sizeof(QhtcCacheHeader) + ser_size);
            rc = api_.serialize(graph_id_, out_buf.data() + sizeof(QhtcCacheHeader), ser_size);
            auto ts1 = Clock::now();
            if (rc == 0) {
                QhtcCacheHeader chdr{};
                chdr.magic = kQhtcMagic;
                chdr.version = kQhtcVersion;
                chdr.qhta_size = qhta_size_;
                chdr.qhta_fnv64 = qhta_hash_;
                chdr.runtime_version = runtime_version_;
                chdr.power_level = cfg.power_level;
                chdr.prealloc_buf_groups = cfg.prealloc_buf_groups;
                chdr.payload_size = ser_size;
                std::memcpy(out_buf.data(), &chdr, sizeof(chdr));
                const bool saved = have_fd_cache
                    ? write_file_bytes_at(cfg.cache_dir_fd, cfg.cache_filename, out_buf.data(), out_buf.size())
                    : write_file_bytes(cfg.cache_path, out_buf.data(), out_buf.size());
                if (saved) {
                    local_stats.saved_cache = true;
                    local_stats.serialized_bytes = ser_size;
                    local_stats.serialize_ms = elapsed_ms(ts0, ts1);
                }
            }
        }
    }

    if (stats) *stats = local_stats;
    return true;
}

bool HtaEngine::execute(const std::vector<const uint8_t *> &inputs,
                        const std::vector<uint32_t> &input_bytes,
                        std::vector<std::vector<uint8_t>> &outputs,
                        uint32_t batch_override,
                        std::string *err) const {
    if (!ready_ || graph_id_ < 0) {
        if (err) *err = "HtaEngine is not initialized";
        return false;
    }
    if (inputs.size() != input_descs_.size() || input_bytes.size() != input_descs_.size()) {
        if (err) *err = "Input count mismatch";
        return false;
    }

    std::vector<hexagon_nn_tensordef> in_defs(input_descs_.size());
    for (size_t i = 0; i < input_descs_.size(); ++i) {
        const auto &d = input_descs_[i];
        uint32_t b = batch_override > 0 ? batch_override : d.shape[0];
        uint32_t expected = 0;
        if (!checked_tensor_byte_size(d, batch_override, expected)) {
            if (err) *err = "Input[" + std::to_string(i) + "] tensor byte size overflow/zero";
            return false;
        }
        if (!inputs[i] || input_bytes[i] < expected || input_bytes[i] > static_cast<uint32_t>(INT32_MAX)) {
            if (err) {
                *err = "Input[" + std::to_string(i) + "] buffer invalid: got " +
                       std::to_string(input_bytes[i]) + ", expected " + std::to_string(expected);
            }
            return false;
        }
        hexagon_nn_tensordef td{};
        td.batches = b;
        td.height = d.shape[1];
        td.width = d.shape[2];
        td.depth = d.shape[3];
        td.data = const_cast<unsigned char *>(inputs[i]);
        td.dataLen = static_cast<int32_t>(input_bytes[i]);
        td.data_valid_len = expected;
        td.unused = 0;
        in_defs[i] = td;
    }

    outputs.resize(output_descs_.size());
    std::vector<hexagon_nn_tensordef> out_defs(output_descs_.size());
    std::vector<uint32_t> expected_out_bytes(output_descs_.size(), 0);
    for (size_t i = 0; i < output_descs_.size(); ++i) {
        const auto &d = output_descs_[i];
        uint32_t expected = 0;
        if (!checked_tensor_byte_size(d, batch_override, expected)) {
            if (err) *err = "Output[" + std::to_string(i) + "] tensor byte size overflow/zero";
            return false;
        }
        expected_out_bytes[i] = expected;
        outputs[i].resize(expected);
        hexagon_nn_tensordef td{};
        td.batches = batch_override > 0 ? batch_override : d.shape[0];
        td.height = d.shape[1];
        td.width = d.shape[2];
        td.depth = d.shape[3];
        td.data = outputs[i].data();
        td.dataLen = static_cast<int32_t>(expected);
        // HARDWARE-VERIFIED REQUIREMENT (PICO 4 Pro /vendor/lib64/libhta_hexagon_runtime.so):
        // Do NOT set data_valid_len = 0; the vendor HTA runtime rejects out_defs[i].data_valid_len == 0
        // with rc = -12 ("Invalid tensor length / data_valid_len 0"). Must pass expected byte count.
        td.data_valid_len = expected;
        td.unused = 0;
        out_defs[i] = td;
    }

    int rc = api_.execute_new(graph_id_,
                              in_defs.data(),
                              static_cast<uint32_t>(in_defs.size()),
                              out_defs.data(),
                              static_cast<uint32_t>(out_defs.size()));
    if (rc != 0) {
        if (err) *err = "hexagon_hta_nn_execute_new failed with rc=" + std::to_string(rc);
        return false;
    }

    for (size_t i = 0; i < out_defs.size(); ++i) {
        if (out_defs[i].data_valid_len != expected_out_bytes[i]) {
            if (err) {
                *err = "Output[" + std::to_string(i) + "] length mismatch: got " +
                       std::to_string(out_defs[i].data_valid_len) + ", expected " +
                       std::to_string(expected_out_bytes[i]);
            }
            return false;
        }
    }
    return true;
}

void HtaEngine::teardown() {
    if (api_.handle && graph_id_ >= 0 && api_.teardown) {
        api_.teardown(graph_id_);
    }
    graph_id_ = -1;
    ready_ = false;
    // P0-5: Never dlclose() the process-global libhta_hexagon_runtime.so handle.
}
