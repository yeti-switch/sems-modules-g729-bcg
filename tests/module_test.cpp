/*
 * The module as sems uses it: g729.cpp built against the sems stub (sems_stub/), driven
 * through its amci exports.
 *
 *  - module_load with the implementation option: none, each variant, invalid ones
 *  - encode of every input size, as sems passes after resampling (11.025/22.05 kHz
 *    prompts give partial frames): one 10 byte frame per started 80 samples
 *  - decode of every payload size: output exactly the size sems pre-computes with
 *    bytes2samples, never more
 * Buffers are allocated with the exact size plus a guard checked after each call
 * (and run under AddressSanitizer when available).
 */
#include "log.h"
#include "AmLcConfig.h"
#include "amci/amci.h"
#include "bcg729_dispatch.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern amci_exports_t amci_exports;

/* sems_stub implementation */
SemsStubConfig AmConfig;
static int log_count[L_DBG + 1];
static std::string last_log[L_DBG + 1];

void sems_stub_log(int level, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    static const char *const names[] = {"ERROR", "WARN", "INFO", "DBG"};
    fprintf(stderr, "  [%s] %s\n", names[level], buf);
    log_count[level]++;
    last_log[level] = buf;
}

static int failures;

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
        fprintf(stderr, __VA_ARGS__); \
        fputc('\n', stderr); \
        failures++; \
    } \
} while (0)

static const unsigned char GUARD = 0xa5;
static const unsigned GUARD_BYTES = 64;

static unsigned char *guarded(unsigned size)
{
    unsigned char *p = (unsigned char *)malloc(size + GUARD_BYTES);
    memset(p + size, GUARD, GUARD_BYTES);
    return p;
}

static bool guard_intact(const unsigned char *p, unsigned size)
{
    for (unsigned i = 0; i < GUARD_BYTES; i++)
        if (p[size + i] != GUARD)
            return false;
    return true;
}

/* module_load with the given module section (nullptr: no section) */
static int load(const char *section)
{
    AmConfig.module_config.clear();
    if (section)
        AmConfig.module_config[MOD_NAME] = section;
    memset(log_count, 0, sizeof(log_count));
    for (auto &s : last_log)
        s.clear();
    return amci_exports.module_load();
}

static void test_load()
{
    unsetenv("G729BCG_IMPL");

    CHECK(load(nullptr) == 0, "load without module section");
    CHECK(log_count[L_INFO] == 1 && log_count[L_WARN] == 0 && log_count[L_ERR] == 0,
        "load without module section: one INFO line expected");
    CHECK(load("") == 0, "load with empty module section");
    CHECK(load("implementation = auto") == 0, "implementation = auto");

    for (const bcg729_impl_t *const *pi = bcg729_impls; *pi; pi++) {
        const bcg729_impl_t *impl = *pi;
        std::string section = std::string("implementation = ") + impl->name;
        int ret = load(section.c_str());
        CHECK(ret == 0, "%s: load returned %d", section.c_str(), ret);
        if (bcg729_impl_supported(impl)) {
            std::string used = std::string("'") + impl->name + "'";
            CHECK(log_count[L_WARN] == 0 && last_log[L_INFO].find(used) != std::string::npos,
                "%s: not used (%s)", section.c_str(), last_log[L_INFO].c_str());
        } else {
            CHECK(log_count[L_WARN] == 1, "%s: unsupported on this cpu, a WARN expected", section.c_str());
        }
    }

    CHECK(load("implementation = avx512") == -1 && log_count[L_ERR] == 1, "unknown implementation must fail");
    CHECK(load("implementation = ") == -1 && log_count[L_ERR] == 1, "empty implementation must fail");
    CHECK(load("implementation = {") == -1 && log_count[L_ERR] == 1, "parse error must fail");
    CHECK(load("unknown_option = 1") == -1 && log_count[L_ERR] == 1, "unknown option must fail");
}

static void test_encode(amci_codec_t *c, long h, const char *impl)
{
    for (unsigned size = 0; size <= 4000; size++) {
        unsigned expect = (size / 2 + 79) / 80 * 10; /* every started frame */
        std::vector<unsigned char> in(size ? size : 1);
        for (unsigned i = 0; i < size; i++)
            in[i] = rand();
        /* exact input size: anything read past it is caught by ASan */
        unsigned char *pcm = (unsigned char *)malloc(size ? size : 1);
        memcpy(pcm, in.data(), size);
        unsigned char *out = guarded(expect);
        int n = c->encode(out, pcm, size, 1, 8000, h);
        CHECK(n == (int)expect, "%s: encode(%u) returned %d, expected %u", impl, size, n, expect);
        CHECK(guard_intact(out, expect), "%s: encode(%u) wrote past %u bytes", impl, size, expect);
        free(out);
        free(pcm);
    }
}

static void test_decode(amci_codec_t *c, long h, const char *impl)
{
    for (unsigned size = 0; size <= 600; size++) {
        unsigned out_bytes = 2 * c->bytes2samples(h, size); /* as sems pre-computes */
        unsigned expect = 2 * ((size / 10) * 80 + (size % 10 == 2 ? 80 : 0));
        CHECK(out_bytes == expect, "%s: bytes2samples(%u) = %u samples, expected %u",
            impl, size, out_bytes / 2, expect / 2);
        unsigned char *payload = (unsigned char *)malloc(size ? size : 1);
        for (unsigned i = 0; i < size; i++)
            payload[i] = rand();
        unsigned char *out = guarded(out_bytes);
        int n = c->decode(out, payload, size, 1, 8000, h);
        CHECK(n == (int)out_bytes, "%s: decode(%u) returned %d, expected %u", impl, size, n, out_bytes);
        CHECK(guard_intact(out, out_bytes), "%s: decode(%u) wrote past %u bytes", impl, size, out_bytes);
        free(out);
        free(payload);
    }
}

int main()
{
    srand(1);
    test_load();

    for (const bcg729_impl_t *const *pi = bcg729_impls; *pi; pi++) {
        const bcg729_impl_t *impl = *pi;
        if (!bcg729_impl_supported(impl)) {
            fprintf(stderr, "%s: not supported by this cpu, skipped\n", impl->name);
            continue;
        }
        std::string section = std::string("implementation = ") + impl->name;
        if (load(section.c_str()) != 0) {
            CHECK(false, "%s: load failed", impl->name);
            continue;
        }
        amci_codec_t *c = &amci_exports.codecs[0];
        long h = c->init("", nullptr);
        CHECK(h != 0, "%s: init failed", impl->name);
        if (!h)
            continue;
        test_encode(c, h, impl->name);
        test_decode(c, h, impl->name);
        c->destroy(h);
    }

    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    else
        fprintf(stderr, "OK\n");
    return failures != 0;
}
