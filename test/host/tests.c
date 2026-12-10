#include <stdio.h>
#include <string.h>
#include "manifest.h"
#include "policy.h"

static int s_checks, s_failed;

#define CHECK(cond)                                                    \
    do {                                                               \
        s_checks++;                                                    \
        if (!(cond)) {                                                 \
            s_failed++;                                                \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                              \
    } while (0)

#define REASON(p, r, t) policy_reason((p), (r), (t), 300)
#define IS(a, b) ((a) && !strcmp((a), (b)))

static void test_policy_reason(void)
{
    policy_t p = {0};
    reading_t r = {.have_climate = true, .temperature_c = 20.0f, .humidity_pct = 40.0f};

    CHECK(IS(REASON(&p, &r, 0), "first"));
    policy_accepted(&p, &r, 100);
    CHECK(REASON(&p, &r, 101) == NULL);

    r.motion = true;
    CHECK(IS(REASON(&p, &r, 101), "motion"));
    policy_accepted(&p, &r, 101);
    CHECK(REASON(&p, &r, 101 + POLICY_MOTION_REPEAT_S - 1) == NULL);
    CHECK(IS(REASON(&p, &r, 101 + POLICY_MOTION_REPEAT_S), "motion continues"));

    r.motion = false;
    policy_accepted(&p, &r, 110);
    /* A climate change waits out the minimum interval since the last climate push. */
    r.temperature_c = 20.5f;
    CHECK(REASON(&p, &r, 110 + POLICY_CLIMATE_MIN_INTERVAL_S - 1) == NULL);
    CHECK(IS(REASON(&p, &r, 110 + POLICY_CLIMATE_MIN_INTERVAL_S), "climate"));
    r.temperature_c = 20.4f;
    CHECK(REASON(&p, &r, 110 + POLICY_CLIMATE_MIN_INTERVAL_S) == NULL);
    r.temperature_c = 20.0f;
    r.humidity_pct = 39.5f;
    CHECK(IS(REASON(&p, &r, 110 + POLICY_CLIMATE_MIN_INTERVAL_S), "climate"));

    r.humidity_pct = 40.0f;
    CHECK(REASON(&p, &r, 110 + 299) == NULL);
    CHECK(IS(REASON(&p, &r, 110 + 300), "heartbeat"));

    /* No climate yet: a later first reading goes out. */
    policy_t q = {0};
    reading_t m = {0};
    policy_accepted(&q, &m, 0);
    CHECK(REASON(&q, &r, POLICY_CLIMATE_MIN_INTERVAL_S) && IS(REASON(&q, &r, POLICY_CLIMATE_MIN_INTERVAL_S), "climate"));
    CHECK(q.climate_sent_at_s == 0);
}

static void test_policy_retry(void)
{
    int d = POLICY_RETRY_FIRST_S;
    CHECK((d = policy_next_retry(d)) == 10);
    CHECK((d = policy_next_retry(d)) == 20);
    CHECK((d = policy_next_retry(d)) == 40);
    CHECK((d = policy_next_retry(d)) == POLICY_RETRY_MAX_S);
    CHECK(policy_next_retry(d) == POLICY_RETRY_MAX_S);
}

static void test_policy_body(void)
{
    char b[96];
    reading_t r = {.motion = true};
    CHECK(policy_body(&r, b, sizeof(b)) && !strcmp(b, "{\"motion\":true}"));
    r = (reading_t){.have_climate = true, .temperature_c = -3.25f, .humidity_pct = 41.0f};
    CHECK(policy_body(&r, b, sizeof(b)) && !strcmp(b, "{\"motion\":false,\"temperature\":-3.2,\"humidity\":41.0}"));
    CHECK(!policy_body(&r, b, 10));
}

#define SHA "00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"

static bool parse(const char *json)
{
    manifest_t m;
    return manifest_parse(json, &m);
}

static void test_manifest(void)
{
    manifest_t m;
    CHECK(manifest_parse("{\"version\":\"0.2.0\",\"project\":\"pihome-sensor-node\",\"sha256\":\"" SHA "\",\"size\":997920}", &m));
    CHECK(!strcmp(m.version, "0.2.0") && !strcmp(m.project, "pihome-sensor-node") && m.size == 997920);
    CHECK(m.sha256[0] == 0x00 && m.sha256[1] == 0x11 && m.sha256[31] == 0xff);

    CHECK(!parse(""));
    CHECK(!parse("{"));
    CHECK(!parse("{\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"\",\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":1}"));
    CHECK(!parse("{\"version\":1,\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"0123456789012345678901234567890123\",\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"00\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"" SHA "0\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"g0112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"-0112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\" 0112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\",\"size\":1}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":0}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":16777217}"));
    CHECK(!parse("{\"version\":\"1\",\"project\":\"p\",\"sha256\":\"" SHA "\",\"size\":\"1\"}"));
}

int main(void)
{
    test_policy_reason();
    test_policy_retry();
    test_policy_body();
    test_manifest();
    if (s_failed) {
        printf("%d of %d checks FAILED\n", s_failed, s_checks);
        return 1;
    }
    printf("%d checks passed\n", s_checks);
    return 0;
}
