/*
 * The module as sems uses it: g729.cpp built against the sems stub (sems_stub/), driven
 * through its amci exports.
 *
 *  - module_load: automatic selection, each variant forced by G729BCG_IMPL, invalid ones
 *  - encode of every input size, as sems passes after resampling (11.025/22.05 kHz
 *    prompts give partial frames): one 10 byte frame per started 80 samples
 *  - decode of every payload size: output exactly the size sems pre-computes with
 *    bytes2samples, never more
 * Inputs end right before an inaccessible page, so a read past them crashes even inside
 * the codec, which is not built with AddressSanitizer; outputs have the exact size plus
 * guard bytes checked after each call (and g729.cpp runs under ASan when available).
 */
#include "log.h"
#include "amci/amci.h"
#include "bcg729_dispatch.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <string>
#include <vector>

extern amci_exports_t amci_exports;
#ifdef AMCI_CONFIGURE
/* defined by AMCI_CONFIGURE in the module */
extern "C" int amci_configure(const char *config);
#endif

/* sems_stub implementation */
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

#ifdef AMCI_DESCRIPTION
/* defined by AMCI_DESCRIPTION in the module */
extern "C" const char *amci_description(void);
#endif

/* the module description (core.show.modules) names the instruction set of the build in use:
   its -march level */
static void check_description(const char *variant)
{
#ifdef AMCI_DESCRIPTION
    static const struct {
        const char *variant, *level;
    } levels[] = {
        { "base", "(x86-64)" },    { "sse42", "(x86-64-v2)" },       { "sse42", "(x86-64-v2)" }, { "avx2", "(x86-64-v3)" },
        { "avx2", "(x86-64-v3)" }, { "avx512", "(x86-64-v4)" },       { "upstream", "(x86-64)" }, { "float", "(x86-64)" },
    };
    const char *level = "?";
    for (const auto &l : levels)
        if (!strcmp(variant, l.variant))
            level = l.level;
    const char *d = amci_description();
    CHECK(d && strstr(d, level) && strstr(d, " build"), "module description '%s' does not name the instruction set of '%s' %s",
          d ? d : "(null)", variant, level);
#else
    (void)variant;
#endif
}

static const unsigned char GUARD = 0xa5;
static const unsigned GUARD_BYTES = 64;

static unsigned char *guarded(unsigned size)
{
    unsigned char *p = (unsigned char *)malloc(size + GUARD_BYTES);
    memset(p + size, GUARD, GUARD_BYTES);
    return p;
}

/* memory ending at an inaccessible page: input of `size` bytes is placed right before it */
struct fenced_t {
    unsigned char *base;
    size_t len;  /* accessible bytes */
};

static fenced_t fence_create(size_t max_size)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    fenced_t f;
    f.len = (max_size + page - 1) / page * page;
    void *p = mmap(nullptr, f.len + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect((unsigned char *)p + f.len, page, PROT_NONE)) {
        perror("fence");
        exit(2);
    }
    f.base = (unsigned char *)p;
    return f;
}

static unsigned char *fence_place(const fenced_t &f, const unsigned char *data, size_t size)
{
    unsigned char *p = f.base + f.len - size;
    memcpy(p, data, size);
    return p;
}

static bool guard_intact(const unsigned char *p, unsigned size)
{
    for (unsigned i = 0; i < GUARD_BYTES; i++)
        if (p[size + i] != GUARD)
            return false;
    return true;
}

/* module_load with G729BCG_IMPL set to impl (nullptr: unset) */
static int load(const char *impl)
{
    if (impl)
        setenv("G729BCG_IMPL", impl, 1);
    else
        unsetenv("G729BCG_IMPL");
    memset(log_count, 0, sizeof(log_count));
    for (auto &s : last_log)
        s.clear();
    return amci_exports.module_load();
}

static bool used(const char *name)
{
    return last_log[L_INFO].find(std::string("'") + name + "'") != std::string::npos;
}

static void test_load()
{
    unsetenv("G729BCG_IMPL");
    const bcg729_impl_t *best = bcg729_select(nullptr);

    CHECK(load(nullptr) == 0 && log_count[L_INFO] == 1 && log_count[L_WARN] == 0 && log_count[L_ERR] == 0,
        "automatic selection: one INFO line expected");
    CHECK(used(best->name), "automatic selection: '%s' expected (%s)", best->name, last_log[L_INFO].c_str());

    for (const bcg729_impl_t *const *pi = bcg729_impls; *pi; pi++) {
        const bcg729_impl_t *impl = *pi;
        CHECK(load(impl->name) == 0, "G729BCG_IMPL=%s: load failed", impl->name);
        if (bcg729_impl_supported(impl))
            CHECK(log_count[L_WARN] == 0 && used(impl->name),
                "G729BCG_IMPL=%s: not used (%s)", impl->name, last_log[L_INFO].c_str());
        else
            CHECK(log_count[L_WARN] == 1 && used(best->name),
                "G729BCG_IMPL=%s: unsupported on this cpu, a WARN and '%s' expected", impl->name, best->name);
        check_description(bcg729_impl_supported(impl) ? impl->name : best->name);
    }

    CHECK(load("avx512") == 0 && log_count[L_WARN] == 1 && used(best->name), "unknown G729BCG_IMPL: WARN and fallback expected");
    CHECK(load("") == 0 && log_count[L_WARN] == 0 && used(best->name), "empty G729BCG_IMPL: automatic selection expected");
}

static const unsigned MAX_INPUT = 4000;
static fenced_t input_fence;

static void test_encode(amci_codec_t *c, long h, const char *impl)
{
    for (unsigned size = 0; size <= MAX_INPUT; size++) {
        unsigned expect = (size / 2 + 79) / 80 * 10; /* every started frame */
        std::vector<unsigned char> in(size ? size : 1);
        for (unsigned i = 0; i < size; i++)
            in[i] = rand();
        unsigned char *pcm = fence_place(input_fence, in.data(), size);
        unsigned char *out = guarded(expect);
        int n = c->encode(out, pcm, size, 1, 8000, h);
        CHECK(n == (int)expect, "%s: encode(%u) returned %d, expected %u", impl, size, n, expect);
        CHECK(guard_intact(out, expect), "%s: encode(%u) wrote past %u bytes", impl, size, expect);
        free(out);
    }
}

static void test_decode(amci_codec_t *c, long h, const char *impl)
{
    for (unsigned size = 0; size <= 600; size++) {
        unsigned out_bytes = 2 * c->bytes2samples(h, size); /* as sems pre-computes */
        unsigned expect = 2 * ((size / 10) * 80 + (size % 10 == 2 ? 80 : 0));
        CHECK(out_bytes == expect, "%s: bytes2samples(%u) = %u samples, expected %u",
            impl, size, out_bytes / 2, expect / 2);
        std::vector<unsigned char> in(size ? size : 1);
        for (unsigned i = 0; i < size; i++)
            in[i] = rand();
        unsigned char *payload = fence_place(input_fence, in.data(), size);
        unsigned char *out = guarded(out_bytes);
        int n = c->decode(out, payload, size, 1, 8000, h);
        CHECK(n == (int)out_bytes, "%s: decode(%u) returned %d, expected %u", impl, size, n, out_bytes);
        CHECK(guard_intact(out, out_bytes), "%s: decode(%u) wrote past %u bytes", impl, size, out_bytes);
        free(out);
    }
}

/*
 * The module's section in sems.conf (amci_configure, before module_load): implementation selects
 * the build; an unknown or unsupported one, an unknown option or a syntax error fails, with an
 * error logged. Ends with automatic selection again.
 */
static void test_configure(const bcg729_impl_t *best)
{
#ifdef AMCI_CONFIGURE
    int errors = log_count[L_ERR];
    CHECK(amci_configure("") == 0 && amci_configure(nullptr) == 0 && log_count[L_ERR] == errors,
          "empty configuration refused");
    CHECK(amci_exports.module_load() == 0 && last_log[L_INFO].find(best->name) != std::string::npos &&
              last_log[L_INFO].find("configured") == std::string::npos,
          "without implementation: '%s' expected (%s)", best->name, last_log[L_INFO].c_str());

    /* every build the CPU runs, configured */
    for (const bcg729_impl_t *const *p = bcg729_impls; *p; p++) {
        if (!bcg729_impl_supported(*p))
            continue;
        std::string cfg = std::string("implementation = ") + (*p)->name;
        CHECK(amci_configure(cfg.c_str()) == 0 && log_count[L_ERR] == errors, "'%s' refused", cfg.c_str());
        CHECK(amci_exports.module_load() == 0 &&
                  last_log[L_INFO].find(std::string("'") + (*p)->name + "'") != std::string::npos &&
                  last_log[L_INFO].find("configured") != std::string::npos,
              "'%s' not used (%s)", cfg.c_str(), last_log[L_INFO].c_str());
    }

    /* refused, each with an error */
    const char *bad[] = { "implementation = avx1024", "implementation = \"\"", "complexity = 2",
                          "implementation = avx2 implementation", "implementation = {" };
    for (const char *cfg : bad) {
        errors = log_count[L_ERR];
        CHECK(amci_configure(cfg) != 0 && log_count[L_ERR] > errors, "'%s' accepted (or no error logged)", cfg);
    }
    for (const bcg729_impl_t *const *p = bcg729_impls; *p; p++) {
        if (bcg729_impl_supported(*p))
            continue;
        std::string cfg = std::string("implementation = ") + (*p)->name;
        errors          = log_count[L_ERR];
        CHECK(amci_configure(cfg.c_str()) != 0 && log_count[L_ERR] > errors,
              "'%s', not supported by this CPU, accepted", cfg.c_str());
    }

    /* automatic selection again */
    CHECK(amci_configure("") == 0 && amci_exports.module_load() == 0 &&
              last_log[L_INFO].find(best->name) != std::string::npos,
          "back to automatic selection: '%s' expected", best->name);
#else
    (void)best;
    printf("sems headers without AMCI_CONFIGURE: configuration not tested\n");
#endif
}

int main()
{
    srand(1);
    input_fence = fence_create(MAX_INPUT);
    test_load();
    test_configure(bcg729_select(nullptr));

    for (const bcg729_impl_t *const *pi = bcg729_impls; *pi; pi++) {
        const bcg729_impl_t *impl = *pi;
        if (!bcg729_impl_supported(impl)) {
            fprintf(stderr, "%s: not supported by this cpu, skipped\n", impl->name);
            continue;
        }
        if (load(impl->name) != 0) {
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
