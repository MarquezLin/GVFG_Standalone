// Checks the public capture API contract on a real card. Build and run it with capture-api-hw-test.ps1.
//   capture_api_hw_test.exe                phases A-C: needs a live signal on channel 0, ~1 minute
//   capture_api_hw_test.exe --events 300   phase D: unplug and replug the input within 300 s
// Exit code: 0 all checks passed, 1 a check failed, 2 not verifiable here (no card, no signal, no events).
#include <gvfg_capture.h>
#include <gvfg_debug.h>
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fail = 0, g_pass = 0;
#define CHECK(c, ...) do { if (c) ++g_pass; else { ++g_fail; std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static uint64_t qpc_ns()
{
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    const uint64_t q = (uint64_t)c.QuadPart, r = (uint64_t)f.QuadPart;
    return (q / r) * 1000000000ull + (q % r) * 1000000000ull / r;
}

template <class T> struct Padded { T value; unsigned char tail[64]; };

static bool all_bytes(const void *p, size_t n, unsigned char b)
{
    const unsigned char *s = (const unsigned char *)p;
    for (size_t i = 0; i < n; ++i) if (s[i] != b) return false;
    return true;
}

// The 4.0 size of each structure that later versions appended to; the SDK must still accept it.
template <class T> static constexpr size_t kOldSize = sizeof(T);
template <> constexpr size_t kOldSize<gvfg_chip_info_t> = offsetof(gvfg_chip_info_t, version_name);
template <> constexpr size_t kOldSize<gvfg_runtime_info_t> = offsetof(gvfg_runtime_info_t, delivered_audio_frames);

// Query-style call: below the 4.0 size -> EINVAL and nothing written; the 4.0 size of an appended
// structure -> same status, only those bytes written; larger -> SDK writes sizeof(T), reports
// sizeof(T), leaves the caller's extra bytes alone; exact -> same status as larger.
template <class T, class F>
static gvfg_status_t sized_query(const char *name, F call, T &out)
{
    Padded<T> p;
    std::memset(&p, 0xCD, sizeof p);
    p.value.struct_size = (uint32_t)kOldSize<T> - 1;
    const gvfg_status_t tooSmall = call(&p.value);
    CHECK(tooSmall == GVFG_EINVAL, "%s tooSmall st=%d", name, tooSmall);
    CHECK(all_bytes((const char *)&p + 4, sizeof p - 4, 0xCD), "%s wrote on EINVAL", name);

    gvfg_status_t old = GVFG_OK;
    if (kOldSize<T> != sizeof(T))
    {
        std::memset(&p, 0xCD, sizeof p);
        p.value.struct_size = (uint32_t)kOldSize<T>;
        old = call(&p.value);
        if (old == GVFG_OK) CHECK(p.value.struct_size == kOldSize<T>, "%s 4.0-size struct_size=%u", name, p.value.struct_size);
        CHECK(all_bytes((const char *)&p + kOldSize<T>, sizeof p - kOldSize<T>, 0xCD), "%s wrote past the 4.0 size", name);
    }

    std::memset(&p, 0xCD, sizeof p);
    p.value.struct_size = (uint32_t)(sizeof(T) + sizeof p.tail);
    const gvfg_status_t big = call(&p.value);
    if (big == GVFG_OK)
    {
        CHECK(p.value.struct_size == sizeof(T), "%s oversized struct_size=%u", name, p.value.struct_size);
        CHECK(all_bytes(p.tail, sizeof p.tail, 0xCD), "%s wrote past sizeof(T)", name);
    }
    std::memset(&out, 0, sizeof out);
    out.struct_size = (uint32_t)sizeof(T);
    const gvfg_status_t st = call(&out);
    CHECK(st == big, "%s exact st=%d oversized st=%d", name, st, big);
    if (kOldSize<T> != sizeof(T)) CHECK(st == old, "%s exact st=%d 4.0-size st=%d", name, st, old);
    if (st == GVFG_OK) CHECK(out.struct_size == sizeof(T), "%s exact struct_size=%u", name, out.struct_size);
    std::printf("  %-22s st=%d (tooSmall=%d)\n", name, st, tooSmall);
    return st;
}

static const char *ev_name(int t)
{
    switch (t)
    {
    case GVFG_EVENT_VIDEO_FORMAT_CHANGED: return "FORMAT_CHANGED";
    case GVFG_EVENT_VIDEO_INPUT_PLUGIN: return "PLUGIN";
    case GVFG_EVENT_VIDEO_INPUT_UNPLUG: return "UNPLUG";
    default: return "UNKNOWN";
    }
}

static void print_mode(const char *tag, const gvfg_video_mode_t &m)
{
    std::printf("  %s: conn=%d if=%d %ux%u rate=%u/%u scan=%d chroma=%d colorimetry=%d range=%d bits=%u size=%u\n", tag,
                m.connected, m.video_interface, m.width, m.height, m.frame_rate_num, m.frame_rate_den, m.scan, m.chroma,
                m.colorimetry, m.range, m.bit_depth, m.struct_size);
}

static bool same_mode(const gvfg_video_mode_t &a, const gvfg_video_mode_t &b)
{
    return a.connected == b.connected && a.video_interface == b.video_interface && a.width == b.width &&
           a.height == b.height && a.frame_rate_num == b.frame_rate_num && a.frame_rate_den == b.frame_rate_den &&
           a.scan == b.scan && a.chroma == b.chroma && a.colorimetry == b.colorimetry && a.range == b.range &&
           a.bit_depth == b.bit_depth;
}

static bool contains(const char *s, const char *k) { return std::strstr(s, k) != nullptr; }

struct Rig
{
    gvfg_handle h = nullptr;
    const int ch = 0;
};

// Reads one frame with a correctly sized struct; checks the per-frame contract against `mode`.
static gvfg_status_t read_checked(Rig &r, gvfg_frame_t &f, uint32_t timeout, const gvfg_video_mode_t &mode,
                                  uint64_t clockFloor, uint64_t &lastTs, uint64_t &lastId)
{
    std::memset(&f, 0, sizeof f);
    f.struct_size = sizeof f;
    const gvfg_status_t st = gvfg_read_channel_frame(r.h, r.ch, &f, timeout);
    if (st != GVFG_OK) return st;
    const uint64_t now = gvfg_get_clock_ns();
    CHECK(f.struct_size == sizeof(gvfg_frame_t), "frame struct_size=%u", f.struct_size);
    CHECK(f.data && f.data_size > 0, "frame data");
    CHECK((uint32_t)f.width == mode.width && (uint32_t)f.height == mode.height, "frame %dx%d mode %ux%u", f.width, f.height, mode.width, mode.height);
    CHECK(f.frame_rate_num == mode.frame_rate_num && f.frame_rate_den == mode.frame_rate_den && f.scan == mode.scan,
          "frame rate %u/%u scan %d vs mode %u/%u scan %d", f.frame_rate_num, f.frame_rate_den, f.scan, mode.frame_rate_num, mode.frame_rate_den, mode.scan);
    CHECK(f.timestamp_ns >= clockFloor && f.timestamp_ns <= now, "frame ts %llu outside [%llu, %llu]", (unsigned long long)f.timestamp_ns, (unsigned long long)clockFloor, (unsigned long long)now);
    CHECK(f.timestamp_ns > lastTs, "frame ts not increasing");
    CHECK(f.frame_id == lastId + 1, "frame_id %llu after %llu", (unsigned long long)f.frame_id, (unsigned long long)lastId);
    lastTs = f.timestamp_ns;
    lastId = f.frame_id;
    return st;
}

static int phase_abc(Rig &r)
{
    std::printf("== A. version, clock, enumerate\n");
    const uint32_t v = gvfg_get_api_version();
    std::printf("  api=%u.%u.%u version=%s lib=%s\n", GVFG_API_VERSION_GET_MAJOR(v), GVFG_API_VERSION_GET_MINOR(v), GVFG_API_VERSION_GET_PATCH(v), gvfg_get_version(), gvfg_get_gigabyte_lib_version());
    CHECK(v == GVFG_API_VERSION, "api version 0x%x", v);
    char headerVersion[32];
    std::snprintf(headerVersion, sizeof headerVersion, "%u.%u.%u", GVFG_API_VERSION_MAJOR, GVFG_API_VERSION_MINOR, GVFG_API_VERSION_PATCH);
    CHECK(std::strcmp(gvfg_get_version(), headerVersion) == 0, "DLL version %s, header %s", gvfg_get_version(), headerVersion);
    {
        const uint64_t a = gvfg_get_clock_ns(), q = qpc_ns(), b = gvfg_get_clock_ns();
        const uint64_t s = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        CHECK(a <= q && q <= b, "clock vs QPC formula");
        CHECK(b <= s && s - b < 10000000ull, "clock vs steady_clock");
    }
    {
        // A value that is not a live handle returns GVFG_EINVAL instead of crashing.
        gvfg_handle h = nullptr;
        CHECK(gvfg_create(&h) == GVFG_OK && h, "create");
        const gvfg_handle variableAddress = reinterpret_cast<gvfg_handle>(&h);
        CHECK(gvfg_open_channel(variableAddress, 0, 0) == GVFG_EINVAL, "open with the address of the handle variable");
        char detail[256] = {};
        CHECK(gvfg_get_channel_last_sdk_error_detail(variableAddress, 0, detail, sizeof detail) == GVFG_EINVAL && detail[0],
              "error detail for a non-handle");
        CHECK(gvfg_destroy(h) == GVFG_OK, "destroy");
        CHECK(gvfg_destroy(h) == GVFG_EINVAL, "second destroy");
        CHECK(gvfg_open_channel(h, 0, 0) == GVFG_EINVAL, "open after destroy");
        CHECK(gvfg_destroy(nullptr) == GVFG_OK, "destroy NULL");
    }
    const int count = gvfg_enumerate_devices(nullptr, 0);
    std::printf("  devices=%d\n", count);
    if (count <= 0) { std::printf("  no device\n"); return 2; }
    {
        gvfg_device_info_t tooSmall[2] = {};
        tooSmall[0].struct_size = tooSmall[1].struct_size = sizeof(gvfg_device_info_t) - 1;
        CHECK(gvfg_enumerate_devices(tooSmall, 2) == GVFG_EINVAL, "enumerate tooSmall");
        // A caller built against a larger, future struct: entries are stride bytes apart.
        const size_t stride = sizeof(gvfg_device_info_t) + 16;
        std::vector<unsigned char> buf(stride * 2, 0xCD);
        for (int i = 0; i < 2; ++i) ((gvfg_device_info_t *)(buf.data() + stride * i))->struct_size = (uint32_t)stride;
        const int n = gvfg_enumerate_devices((gvfg_device_info_t *)buf.data(), 2);
        CHECK(n == count, "enumerate oversized n=%d", n);
        for (int i = 0; i < 2; ++i)
        {
            const gvfg_device_info_t *e = (const gvfg_device_info_t *)(buf.data() + stride * i);
            if (i < n)
            {
                CHECK(e->struct_size == sizeof(gvfg_device_info_t), "entry %d struct_size %u", i, e->struct_size);
                CHECK(e->name[0] != 0, "entry %d name", i);
                CHECK(all_bytes(buf.data() + stride * i + sizeof(gvfg_device_info_t), 16, 0xCD), "entry %d tail written", i);
                std::printf("  device %d: %s\n", i, e->name);
            }
            else
                CHECK(all_bytes(buf.data() + stride * i + 4, stride - 4, 0xCD), "entry %d past count written", i);
        }
    }

    std::printf("== B. open, sized queries, video mode before start\n");
    CHECK(gvfg_create(&r.h) == GVFG_OK, "create");
    gvfg_status_t st = gvfg_open_channel(r.h, 0, r.ch);
    CHECK(st == GVFG_OK, "open st=%d", st);
    if (st != GVFG_OK) return 2;
    void *wait = nullptr;
    CHECK(gvfg_get_channel_event_wait_handle(r.h, r.ch, &wait) == GVFG_OK && wait, "wait handle");
    CHECK(gvfg_get_channel_event_wait_handle(r.h, r.ch, nullptr) == GVFG_EINVAL, "wait handle null out");

    gvfg_signal_status_t sig;
    gvfg_hdmi_info_t hdmi;
    gvfg_hdmi_audio_info_t hdmiAudio;
    gvfg_sdi_info_t sdi;
    gvfg_chip_info_t chip;
    gvfg_runtime_info_t rt;
    gvfg_video_mode_t mode;
    sized_query("signal_status", [&](gvfg_signal_status_t *p) { return gvfg_get_channel_signal_status(r.h, r.ch, p); }, sig);
    const gvfg_status_t hs = sized_query("hdmi_info", [&](gvfg_hdmi_info_t *p) { return gvfg_get_channel_hdmi_info(r.h, r.ch, p); }, hdmi);
    sized_query("hdmi_audio_info", [&](gvfg_hdmi_audio_info_t *p) { return gvfg_get_channel_hdmi_audio_info(r.h, r.ch, p); }, hdmiAudio);
    const gvfg_status_t ss = sized_query("sdi_info", [&](gvfg_sdi_info_t *p) { return gvfg_get_channel_sdi_info(r.h, r.ch, p); }, sdi);
    sized_query("chip_info", [&](gvfg_chip_info_t *p) { return gvfg_get_chip_info(r.h, p); }, chip);
    sized_query("runtime_info", [&](gvfg_runtime_info_t *p) { return gvfg_get_channel_runtime_info(r.h, r.ch, p); }, rt);
    const gvfg_status_t ms = sized_query("video_mode", [&](gvfg_video_mode_t *p) { return gvfg_get_channel_video_mode(r.h, r.ch, p); }, mode);
    std::printf("  signal: conn=%d %dx%d fmt=%d bits=%d if=%d\n", sig.connected, sig.width, sig.height, sig.pixel_format, sig.bit_depth, sig.video_interface);
    std::printf("  hdmi: conn=%d %ux%u fps=%u(%s) cf=%u(%s) cs=0x%x(%s) bits=%u\n", hdmi.connected, hdmi.width, hdmi.height, hdmi.fps, hdmi.fps_name,
                hdmi.color_format, hdmi.color_format_name, hdmi.color_space, hdmi.color_space_name, hdmi.bit_depth);
    std::printf("  hdmi audio: conn=%d freq=%s bits=%u ch=%u fmt=%s\n", hdmiAudio.connected, hdmiAudio.sample_frequency_name, hdmiAudio.bits_per_sample, hdmiAudio.channels, hdmiAudio.format_name);
    std::printf("  sdi: conn=%d res=%s fps=%d(%s) progressive=%d scan=%s\n", sdi.connected, sdi.resolution_name, (int)sdi.fps, sdi.fps_name, sdi.progressive, sdi.scan_name);
    std::printf("  chip: date=%08x time=%08x name=\"%s\"\n", chip.version_date, chip.version_time, chip.version_name);
    {
        // version_name is the hex digits of version_date and version_time read as YYYY-MM-DD HH:MM:SS.
        char expected[32];
        std::snprintf(expected, sizeof expected, "%08X%06X", chip.version_date, chip.version_time);
        const std::string e(expected), n(chip.version_name);
        CHECK(n.size() == 19 && n.substr(0, 4) == e.substr(0, 4) && n.substr(5, 2) == e.substr(4, 2) && n.substr(8, 2) == e.substr(6, 2) &&
                  n.substr(11, 2) == e.substr(8, 2) && n.substr(14, 2) == e.substr(10, 2) && n.substr(17, 2) == e.substr(12, 2),
              "chip version_name \"%s\" vs %08x %06x", chip.version_name, chip.version_date, chip.version_time);
    }
    std::printf("  names: interface=%s scan=%s chroma=%s colorimetry=%s range=%s\n", gvfg_video_interface_name(sig.video_interface),
                gvfg_scan_name(mode.scan), gvfg_input_chroma_name(mode.chroma), gvfg_colorimetry_name(mode.colorimetry), gvfg_color_range_name(mode.range));
    CHECK(std::strcmp(gvfg_video_interface_name(sig.video_interface), "Unknown") != 0, "interface %d has no name", sig.video_interface);
    CHECK(std::strcmp(gvfg_event_type_name(GVFG_EVENT_VIDEO_INPUT_UNPLUG), "Video input unplugged") == 0 &&
              std::strcmp(gvfg_event_type_name(1234), "Unknown") == 0,
          "event type names");
    print_mode("mode before start", mode);
    if (!sig.connected) { std::printf("  no signal on channel 0\n"); return 2; }
    CHECK(ms == GVFG_OK, "video_mode st=%d", ms);
    CHECK(mode.connected && mode.video_interface == sig.video_interface, "mode conn/interface");
    CHECK((int)mode.width == sig.width && (int)mode.height == sig.height, "mode size vs signal");
    if (sig.video_interface == GVFG_INPUT_INTERFACE_HDMI && hs == GVFG_OK)
    {
        // Expected values come from the vendor's own HDMI report, not from SDK code.
        CHECK(mode.width == hdmi.width && mode.height == hdmi.height, "mode size vs hdmi");
        CHECK(mode.frame_rate_num == hdmi.fps && mode.frame_rate_den == 1, "mode rate vs hdmi fps");
        CHECK(mode.scan == GVFG_SCAN_UNKNOWN, "HDMI scan must be UNKNOWN");
        CHECK(mode.bit_depth == hdmi.bit_depth, "mode bit depth vs hdmi");
        const char *cf = hdmi.color_format_name, *cs = hdmi.color_space_name;
        const int chroma = contains(cf, "RGB") ? GVFG_INPUT_CHROMA_RGB : (contains(cf, "444") || contains(cf, "4:4:4")) ? GVFG_INPUT_CHROMA_YUV_444
                         : (contains(cf, "422") || contains(cf, "4:2:2")) ? GVFG_INPUT_CHROMA_YUV_422 : (contains(cf, "420") || contains(cf, "4:2:0")) ? GVFG_INPUT_CHROMA_YUV_420 : -1;
        if (chroma >= 0) CHECK(mode.chroma == chroma, "chroma %d vs name '%s'", mode.chroma, cf);
        const int col = contains(cs, "2020") ? GVFG_COLORIMETRY_BT2020 : contains(cs, "709") ? GVFG_COLORIMETRY_BT709 : contains(cs, "601") ? GVFG_COLORIMETRY_BT601 : -1;
        if (col >= 0) CHECK(mode.colorimetry == col, "colorimetry %d vs name '%s'", mode.colorimetry, cs);
        const int range = (contains(cs, "Full") || contains(cs, "FULL") || contains(cs, "full")) ? GVFG_COLOR_RANGE_FULL
                        : (contains(cs, "Limit") || contains(cs, "LIMIT") || contains(cs, "limit")) ? GVFG_COLOR_RANGE_LIMITED : -1;
        if (range >= 0) CHECK(mode.range == range, "range %d vs name '%s'", mode.range, cs);
        std::printf("  name-derived expectations: chroma=%d colorimetry=%d range=%d (-1 = name has no keyword)\n", chroma, col, range);
    }
    if (sig.video_interface == GVFG_INPUT_INTERFACE_SDI && ss == GVFG_OK && sdi.connected)
    {
        // The rate comes from the vendor's fps text; the rest is the SDI column of GVFG_CUSTOMER_API.md.
        const double named = std::atof(sdi.fps_name);
        const double rate = mode.frame_rate_den ? (double)mode.frame_rate_num / mode.frame_rate_den : 0.0;
        if (named > 0) CHECK(std::fabs(rate - named) < 0.01, "mode rate %u/%u vs sdi fps '%s'", mode.frame_rate_num, mode.frame_rate_den, sdi.fps_name);
        CHECK(mode.scan == (sdi.progressive ? GVFG_SCAN_PROGRESSIVE : GVFG_SCAN_INTERLACED), "scan %d vs sdi progressive %d", mode.scan, sdi.progressive);
        CHECK(mode.chroma == GVFG_INPUT_CHROMA_YUV_422 && mode.bit_depth == 10 && mode.range == GVFG_COLOR_RANGE_LIMITED, "SDI chroma/bits/range");
        CHECK(mode.colorimetry == (mode.height >= 720 ? GVFG_COLORIMETRY_BT709 : GVFG_COLORIMETRY_BT601), "SDI colorimetry %d for height %u", mode.colorimetry, mode.height);
    }

    std::printf("== C. start, frames, audio, release/GPU/debug sizing, restart\n");
    const bool audioIn = hdmiAudio.connected != 0;
    CHECK(gvfg_set_channel_audio_enabled(r.h, r.ch, 1) == GVFG_OK, "audio enable");
    const uint64_t startClock = gvfg_get_clock_ns();
    st = gvfg_start_channel(r.h, r.ch);
    CHECK(st == GVFG_OK, "start st=%d", st);
    if (st != GVFG_OK) return 1;
    gvfg_video_mode_t running;
    sized_query("video_mode running", [&](gvfg_video_mode_t *p) { return gvfg_get_channel_video_mode(r.h, r.ch, p); }, running);
    CHECK(same_mode(running, mode), "running mode differs from pre-start mode");
    CHECK(WaitForSingleObject((HANDLE)wait, 0) == WAIT_TIMEOUT, "wait handle signaled with no event");
    gvfg_audio_format_t af;
    const gvfg_status_t afs = sized_query("audio_format", [&](gvfg_audio_format_t *p) { return gvfg_get_channel_audio_format(r.h, r.ch, p); }, af);
    if (afs == GVFG_OK) std::printf("  audio format: %u Hz %u ch %u bit\n", af.sample_rate, af.channels, af.bits_per_sample);

    uint64_t lastTs = 0, lastId = 0, delivered = 0;
    gvfg_frame_t f;
    // Read with a too-small struct: EINVAL and no frame consumed (next id stays contiguous).
    {
        gvfg_frame_t bad{};
        bad.struct_size = sizeof bad - 1;
        CHECK(gvfg_read_channel_frame(r.h, r.ch, &bad, 1000) == GVFG_EINVAL, "read tooSmall");
    }
    st = read_checked(r, f, 2000, mode, startClock, lastTs, lastId);
    CHECK(st == GVFG_OK && f.frame_id == 1, "first frame st=%d id=%llu", st, (unsigned long long)f.frame_id);
    if (st != GVFG_OK) return 1;
    ++delivered;
    {
        // Release with a too-small struct must not release; the real release must then succeed.
        gvfg_frame_t copy = f;
        copy.struct_size = 4;
        CHECK(gvfg_release_channel_frame(r.h, r.ch, &copy) == GVFG_EINVAL, "release tooSmall");
        // GPU convert while the frame is held.
        const int rowBytes = f.width * 4;
        std::vector<unsigned char> bgra((size_t)rowBytes * f.height);
        gvfg_gpu_output_buffer_t out{};
        out.data = bgra.data();
        out.data_size = bgra.size();
        out.row_bytes = rowBytes;
        out.pixel_format = GVFG_GPU_OUTPUT_BGRA8;
        out.struct_size = sizeof out - 1;
        CHECK(gvfg_gpu_convert_to_buffer(&f, &out) == GVFG_EINVAL, "gpu output tooSmall");
        out.struct_size = sizeof out;
        CHECK(gvfg_gpu_convert_to_buffer(&copy, &out) == GVFG_EINVAL, "gpu source tooSmall");
        const gvfg_status_t gs = gvfg_gpu_convert_to_buffer(&f, &out);
        CHECK(gs == GVFG_OK, "gpu convert st=%d", gs);
        size_t nonzero = 0;
        for (size_t i = 0; i < bgra.size(); i += 4) nonzero += (bgra[i] | bgra[i + 1] | bgra[i + 2]) != 0;
        std::printf("  gpu bgra8 st=%d, non-black pixels=%zu of %zu\n", gs, nonzero, bgra.size() / 4);
        CHECK(gvfg_gpu_convert_to_bgra8(&f, bgra.data(), bgra.size(), rowBytes) == GVFG_OK, "gpu bgra8 wrapper");
        CHECK(gvfg_release_channel_frame(r.h, r.ch, &f) == GVFG_OK, "release");
    }
    {
        // Internal profiled read used by the Viewer.
        gvfg_frame_t df{};
        gvfg_debug_frame_read_timing_t timing{};
        df.struct_size = sizeof df - 1;
        CHECK(gvfg_debug_read_channel_frame_profiled(r.h, r.ch, &df, &timing, 1000) == GVFG_EINVAL, "debug read tooSmall");
        df.struct_size = sizeof df;
        const gvfg_status_t ds = gvfg_debug_read_channel_frame_profiled(r.h, r.ch, &df, &timing, 2000);
        CHECK(ds == GVFG_OK && df.struct_size == sizeof df && df.frame_id == lastId + 1 && df.frame_rate_num == mode.frame_rate_num,
              "debug read st=%d id=%llu", ds, (unsigned long long)df.frame_id);
        if (ds == GVFG_OK) { lastId = df.frame_id; lastTs = df.timestamp_ns; ++delivered; gvfg_release_channel_frame(r.h, r.ch, &df); }
    }

    // Three timed windows: frames, audio, and the measured input rate.
    const double windowSec = 15.0;
    std::vector<double> periods;
    uint64_t audioBlocks = 0, audioBytes = 0, audioLastId = 0, audioLastTs = 0;
    bool audioSizedChecked = false;
    {
        gvfg_audio_frame_t s{};
        s.struct_size = sizeof s - 1;
        CHECK(gvfg_read_channel_audio_frame(r.h, r.ch, &s, 100) == GVFG_EINVAL, "audio read tooSmall");
    }
    for (int w = 0; w < 3; ++w)
    {
        std::vector<uint64_t> ts;
        const uint64_t end = gvfg_get_clock_ns() + (uint64_t)(windowSec * 1e9);
        while (gvfg_get_clock_ns() < end)
        {
            st = read_checked(r, f, 5, mode, startClock, lastTs, lastId);
            if (st == GVFG_OK)
            {
                ++delivered;
                ts.push_back(f.timestamp_ns);
                CHECK(gvfg_release_channel_frame(r.h, r.ch, &f) == GVFG_OK, "release");
            }
            else CHECK(st == GVFG_ETIMEOUT, "read st=%d", st);
            for (;;)
            {
                gvfg_audio_frame_t a{};
                a.struct_size = sizeof a;
                const gvfg_status_t as = gvfg_read_channel_audio_frame(r.h, r.ch, &a, 0);
                if (as != GVFG_OK) { CHECK(as == GVFG_ETIMEOUT, "audio read st=%d", as); break; }
                const uint64_t now = gvfg_get_clock_ns();
                CHECK(a.struct_size == sizeof a && a.data && a.data_size > 0, "audio frame");
                CHECK(a.timestamp_ns >= startClock && a.timestamp_ns <= now && a.timestamp_ns > audioLastTs, "audio ts");
                CHECK(a.frame_id == audioLastId + 1, "audio id %llu after %llu", (unsigned long long)a.frame_id, (unsigned long long)audioLastId);
                if (afs == GVFG_OK) CHECK(a.sample_rate == af.sample_rate && a.channels == af.channels && a.bits_per_sample == af.bits_per_sample, "audio frame format");
                if (!audioSizedChecked)
                {
                    gvfg_audio_frame_t copy = a;
                    copy.struct_size = 4;
                    CHECK(gvfg_release_channel_audio_frame(r.h, r.ch, &copy) == GVFG_EINVAL, "audio release tooSmall");
                    audioSizedChecked = true;
                }
                audioLastId = a.frame_id;
                audioLastTs = a.timestamp_ns;
                ++audioBlocks;
                audioBytes += a.data_size;
                CHECK(gvfg_release_channel_audio_frame(r.h, r.ch, &a) == GVFG_OK, "audio release");
            }
        }
        // Period = span / intervals, each gap rounded to whole periods so a dropped frame is not one long period.
        std::vector<double> d;
        for (size_t i = 1; i < ts.size(); ++i) d.push_back((double)(ts[i] - ts[i - 1]));
        if (d.size() < 10) { CHECK(false, "window %d only %zu frames", w, ts.size()); continue; }
        std::vector<double> sorted = d;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        const double median = sorted[sorted.size() / 2];
        uint64_t intervals = 0, gaps = 0;
        double maxGap = 0;
        for (double x : d) { const uint64_t k = (uint64_t)std::llround(x / median); intervals += k; gaps += k > 1; maxGap = std::max(maxGap, x); }
        const double period = (double)(ts.back() - ts.front()) / (double)intervals;
        periods.push_back(period);
        std::printf("  window %d: frames=%zu intervals=%llu skipped=%llu period=%.4f ms (%.4f Hz) median=%.3f ms max gap=%.3f ms\n", w, ts.size(),
                    (unsigned long long)intervals, (unsigned long long)gaps, period / 1e6, 1e9 / period, median / 1e6, maxGap / 1e6);
    }
    std::printf("  audio: blocks=%llu bytes=%llu (input audio %s)\n", (unsigned long long)audioBlocks, (unsigned long long)audioBytes, audioIn ? "present" : "absent");
    if (audioIn) CHECK(audioBlocks > 0, "no audio blocks with HDMI audio present");
    if (audioBlocks && afs == GVFG_OK)
    {
        const double expected = 3 * windowSec * af.sample_rate * af.channels * af.bits_per_sample / 8;
        std::printf("  audio bytes vs %.0f s of PCM: %.3f\n", 3 * windowSec, audioBytes / expected);
    }
    if (!periods.empty())
    {
        const double lo = *std::min_element(periods.begin(), periods.end()), hi = *std::max_element(periods.begin(), periods.end());
        const double rate = (double)mode.frame_rate_num / (mode.frame_rate_den ? mode.frame_rate_den : 1);
        std::printf("  measured rate %.4f..%.4f Hz over %zu windows of %.0f s; SDK reports %u/%u = %.4f Hz\n", 1e9 / hi, 1e9 / lo, periods.size(), windowSec,
                    mode.frame_rate_num, mode.frame_rate_den, rate);
        // 0.2% admits HDMI's integer rate for a 1000/1001 source (0.1%) and the startup burst in the
        // first window; a field rate reported for frames (2x) or a wrong rate code fails.
        if (mode.frame_rate_den)
            for (double p : periods)
                CHECK(std::fabs(1e9 / p / rate - 1.0) < 0.002, "measured %.4f Hz vs reported %.4f Hz", 1e9 / p, rate);
    }
    sized_query("runtime_info running", [&](gvfg_runtime_info_t *p) { return gvfg_get_channel_runtime_info(r.h, r.ch, p); }, rt);
    CHECK(rt.delivered_frames == delivered, "runtime delivered %llu vs read %llu", (unsigned long long)rt.delivered_frames, (unsigned long long)delivered);
    std::printf("  runtime: delivered=%llu capture_fps=%.3f audio frames=%llu samples=%llu\n", (unsigned long long)rt.delivered_frames, rt.capture_fps,
                (unsigned long long)rt.delivered_audio_frames, (unsigned long long)rt.delivered_audio_samples);
    CHECK(rt.delivered_audio_frames == audioBlocks, "runtime audio frames %llu vs read %llu", (unsigned long long)rt.delivered_audio_frames,
          (unsigned long long)audioBlocks);
    if (afs == GVFG_OK && af.channels && af.bits_per_sample >= 8)
    {
        const uint64_t samples = audioBytes / (af.channels * (af.bits_per_sample / 8));
        CHECK(rt.delivered_audio_samples == samples, "runtime audio samples %llu vs read %llu", (unsigned long long)rt.delivered_audio_samples,
              (unsigned long long)samples);
    }
    CHECK(rt.capture_fps > 0.0, "capture_fps %.3f while reading", rt.capture_fps);
    // capture_fps counts frames returned by gvfg_read_channel_frame(). Stop reading while the channel
    // runs: within the 1 s window the last rate is kept, after it the rate is 0, not the last value.
    {
        const double readingFps = rt.capture_fps;
        Sleep(500);
        sized_query("runtime_info idle 0.5 s", [&](gvfg_runtime_info_t *p) { return gvfg_get_channel_runtime_info(r.h, r.ch, p); }, rt);
        std::printf("  runtime after 0.5 s without reads: capture_fps=%.3f\n", rt.capture_fps);
        CHECK(rt.capture_fps == readingFps, "capture_fps changed to %.3f within the window (was %.3f)", rt.capture_fps, readingFps);
        Sleep(1000);
        sized_query("runtime_info idle 1.5 s", [&](gvfg_runtime_info_t *p) { return gvfg_get_channel_runtime_info(r.h, r.ch, p); }, rt);
        std::printf("  runtime after 1.5 s without reads: capture_fps=%.3f delivered=%llu\n", rt.capture_fps, (unsigned long long)rt.delivered_frames);
        CHECK(rt.capture_fps == 0.0, "capture_fps %.3f after 1.5 s without reads, expected 0", rt.capture_fps);
        CHECK(rt.delivered_frames == delivered, "delivered changed without reads: %llu vs %llu", (unsigned long long)rt.delivered_frames, (unsigned long long)delivered);
    }
    gvfg_event_t ev;
    const gvfg_status_t es = sized_query("poll_event (empty)", [&](gvfg_event_t *p) { return gvfg_poll_channel_event(r.h, r.ch, p, 0); }, ev);
    CHECK(es == GVFG_ETIMEOUT, "unexpected event during steady capture: st=%d type=%s", es, ev_name(ev.type));

    CHECK(gvfg_stop_channel(r.h, r.ch) == GVFG_OK, "stop");
    gvfg_video_mode_t stopped;
    sized_query("video_mode stopped", [&](gvfg_video_mode_t *p) { return gvfg_get_channel_video_mode(r.h, r.ch, p); }, stopped);
    CHECK(same_mode(stopped, mode), "mode after stop differs");
    const uint64_t restartClock = gvfg_get_clock_ns();
    CHECK(gvfg_start_channel(r.h, r.ch) == GVFG_OK, "restart");
    sized_query("runtime_info restarted", [&](gvfg_runtime_info_t *p) { return gvfg_get_channel_runtime_info(r.h, r.ch, p); }, rt);
    CHECK(rt.delivered_frames == 0 && rt.delivered_audio_frames == 0 && rt.delivered_audio_samples == 0,
          "runtime counters after restart: frames=%llu audio frames=%llu samples=%llu", (unsigned long long)rt.delivered_frames,
          (unsigned long long)rt.delivered_audio_frames, (unsigned long long)rt.delivered_audio_samples);
    lastTs = 0;
    lastId = 0;
    int restarted = 0;
    for (int i = 0; i < 60; ++i)
        if (read_checked(r, f, 1000, mode, restartClock, lastTs, lastId) == GVFG_OK) { ++restarted; gvfg_release_channel_frame(r.h, r.ch, &f); }
    CHECK(restarted == 60, "frames after restart %d", restarted);
    std::printf("  restart: %d frames, ids 1..%llu\n", restarted, (unsigned long long)lastId);
    CHECK(gvfg_stop_channel(r.h, r.ch) == GVFG_OK, "stop 2");
    return 0;
}

// Phase D: the operator unplugs and replugs the input. Checks the event payload, wait handle and mode.
static int phase_d(Rig &r, int seconds)
{
    std::printf("== D. events (unplug and replug the input within %d s)\n", seconds);
    CHECK(gvfg_create(&r.h) == GVFG_OK, "create");
    if (gvfg_open_channel(r.h, 0, r.ch) != GVFG_OK) { std::printf("  open failed\n"); return 2; }
    void *wait = nullptr;
    CHECK(gvfg_get_channel_event_wait_handle(r.h, r.ch, &wait) == GVFG_OK && wait, "wait handle");
    gvfg_video_mode_t mode{};
    mode.struct_size = sizeof mode;
    CHECK(gvfg_get_channel_video_mode(r.h, r.ch, &mode) == GVFG_OK, "mode");
    print_mode("mode at start", mode);
    if (!mode.connected) { std::printf("  start with the signal connected\n"); return 2; }
    const uint64_t startClock = gvfg_get_clock_ns();
    CHECK(gvfg_start_channel(r.h, r.ch) == GVFG_OK, "start");
    std::printf("  READY: unplug the HDMI input now, wait ~5 s, plug it back in.\n");
    std::fflush(stdout);

    uint64_t lastTs = 0, lastId = 0, lastEvTs = startClock, framesAfterPlugin = 0;
    int unplugs = 0, plugins = 0, formats = 0;
    bool connected = true;
    gvfg_video_mode_t expect = mode;
    const uint64_t end = startClock + (uint64_t)seconds * 1000000000ull;
    while (gvfg_get_clock_ns() < end)
    {
        if (WaitForSingleObject((HANDLE)wait, 0) == WAIT_OBJECT_0)
        {
            gvfg_event_t bad{};
            bad.struct_size = sizeof bad - 1;
            CHECK(gvfg_poll_channel_event(r.h, r.ch, &bad, 0) == GVFG_EINVAL, "poll tooSmall");
            CHECK(WaitForSingleObject((HANDLE)wait, 0) == WAIT_OBJECT_0, "EINVAL poll consumed the event");
            for (;;)
            {
                Padded<gvfg_event_t> p;
                std::memset(&p, 0xCD, sizeof p);
                p.value.struct_size = sizeof(gvfg_event_t) + sizeof p.tail;
                const gvfg_status_t st = gvfg_poll_channel_event(r.h, r.ch, &p.value, 0);
                if (st == GVFG_ETIMEOUT) break;
                CHECK(st == GVFG_OK, "poll st=%d", st);
                if (st != GVFG_OK) break;
                const gvfg_event_t &e = p.value;
                const uint64_t now = gvfg_get_clock_ns();
                std::printf("  event %s ts=+%.3f s last_frame_id=%llu (last read %llu)\n", ev_name(e.type), (e.timestamp_ns - startClock) / 1e9,
                            (unsigned long long)e.last_frame_id, (unsigned long long)lastId);
                print_mode("  event mode", e.mode);
                CHECK(e.struct_size == sizeof(gvfg_event_t) && e.mode.struct_size == sizeof(gvfg_video_mode_t), "event sizes %u/%u", e.struct_size, e.mode.struct_size);
                CHECK(all_bytes(p.tail, sizeof p.tail, 0xCD), "event wrote past sizeof");
                CHECK(e.timestamp_ns >= lastEvTs && e.timestamp_ns <= now, "event ts");
                CHECK(e.last_frame_id <= lastId, "last_frame_id %llu beyond frames read %llu", (unsigned long long)e.last_frame_id, (unsigned long long)lastId);
                lastEvTs = e.timestamp_ns;
                if (e.type == GVFG_EVENT_VIDEO_INPUT_UNPLUG)
                {
                    ++unplugs;
                    connected = false;
                    CHECK(!e.mode.connected, "unplug event mode still connected");
                }
                else
                {
                    if (e.type == GVFG_EVENT_VIDEO_INPUT_PLUGIN) ++plugins; else ++formats;
                    CHECK(e.mode.connected && e.mode.width && e.mode.height && e.mode.frame_rate_num, "plugin/format event mode incomplete");
                    connected = e.mode.connected != 0;
                    expect = e.mode;
                    framesAfterPlugin = 0;
                }
            }
            CHECK(WaitForSingleObject((HANDLE)wait, 0) == WAIT_TIMEOUT, "wait handle still signaled after draining");
            if (connected)
            {
                gvfg_video_mode_t now{};
                now.struct_size = sizeof now;
                const gvfg_status_t ms = gvfg_get_channel_video_mode(r.h, r.ch, &now);
                CHECK(ms == GVFG_OK && same_mode(now, expect), "get_video_mode after event st=%d differs from event mode", ms);
            }
        }
        gvfg_frame_t f;
        const gvfg_status_t st = read_checked(r, f, 20, expect, startClock, lastTs, lastId);
        if (st == GVFG_OK)
        {
            if (plugins || formats) ++framesAfterPlugin;
            gvfg_release_channel_frame(r.h, r.ch, &f);
        }
        if (unplugs && plugins && formats && framesAfterPlugin >= 120) break;
    }
    std::printf("  observed: unplug=%d plugin=%d format_changed=%d frames after last plugin/format=%llu\n", unplugs, plugins, formats, (unsigned long long)framesAfterPlugin);
    gvfg_stop_channel(r.h, r.ch);
    if (!unplugs || !plugins) { std::printf("  NOT VERIFIED: no unplug/replug seen\n"); return 2; }
    CHECK(framesAfterPlugin >= 120, "frames did not resume after replug");
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    Rig r;
    int code;
    if (argc >= 3 && std::strcmp(argv[1], "--events") == 0) code = phase_d(r, std::atoi(argv[2]));
    else code = phase_abc(r);
    if (r.h) gvfg_destroy(r.h);
    std::printf("== RESULT: %d passed, %d failed%s\n", g_pass, g_fail, code == 2 ? " (NOT VERIFIABLE)" : "");
    if (g_fail) return 1;
    return code;
}
