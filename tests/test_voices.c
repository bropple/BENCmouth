/*
 * BENCmouth - voice preset tests, and the BENCmouth Retro golden reference
 *
 * The contract this file enforces: BENCmouth Retro does not drift. Naturalness
 * features arrive as parameters whose off setting reproduces the older
 * behaviour, and Retro leaves them off, so its output should be stable across
 * every future change to the synthesizer.
 *
 * The fingerprint below is deliberately not a checksum. A checksum tells you
 * something changed and nothing else; these measurements tell you *what*
 * changed - overall level, timing, or brightness - which is the difference
 * between a five-minute fix and an afternoon.
 *
 * If a legitimate change to the DSP moves these numbers, that is a decision to
 * make consciously: re-measure, paste the new values, and say so in the commit.
 * Updating them silently is how a pinned voice stops being pinned.
 */

#include "bm_fixed.h"
#include "bm_frames.h"
#include "bm_glottis.h"
#include "bm_synth.h"

#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>

#define FS       22050.0f
#define FRAME_HZ 100.0f
#define NSLICES  8

/* The reference utterance. Long enough to exercise vowels, a diphthong,
 * liquids, a nasal-free stop, and a silence. */
#define REFERENCE_UTTERANCE "HH AH0 L OW1 SIL W ER1 L D"

/* Measured 2026-08-03 from BENCmouth Retro, at the commit where the two-axis
 * throat/mouth voice model landed. That build was verified to render
 * byte-identical WAVs to the ones that established the voice, so these numbers
 * describe the original sound and not merely the current one. */
#define REF_SAMPLES 29040
#define REF_PEAK    0.565104
#define REF_RMS     0.113757
#define REF_ZCR     0.039222
static const double REF_SLICE_RMS[NSLICES] = {
    0.083969, 0.135790, 0.156878, 0.136671,
    0.049084, 0.123383, 0.118283, 0.055871
};

/* Tolerances. Tight enough that a real change trips them, loose enough to
 * survive a different compiler's floating-point scheduling. */
#define TOL_REL   0.02
#define TOL_ABS   0.002

/* Zero-crossing rate is the one measure that a fixed-point build genuinely
 * cannot match, and it is worth being precise about why rather than loosening
 * everything.
 *
 * The reference describes the float path. Q18 quantization adds a noise floor
 * around 3.8e-6, which is nothing next to the signal - peak, RMS and all eight
 * envelope slices still land inside the ordinary tolerance - but a sample
 * sitting a hair either side of zero gets flipped by it, and every flip is an
 * extra crossing. Measured 0.0438 against 0.0392: 12% more crossings from a
 * perturbation 40 dB below the signal.
 *
 * That is a property of integer arithmetic, not drift in the voice, so the
 * fixed-point build gets its own bound and the float build keeps the strict
 * one. */
#if BM_FIXED_POINT
#define TOL_ZCR_REL 0.20
#else
#define TOL_ZCR_REL TOL_REL
#endif

static int failures = 0;

static void check(int ok, const char *what)
{
    printf("  %-58s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

static void check_close_rel(double got, double want, double rel, const char *what)
{
    double tol = TOL_ABS + fabs(want) * rel;
    int    ok = fabs(got - want) <= tol;
    printf("  %-40s %s  got %.6f want %.6f\n",
           what, ok ? "ok  " : "FAIL", got, want);
    if (!ok) failures++;
}

static void check_close(double got, double want, const char *what)
{
    double tol = TOL_ABS + fabs(want) * TOL_REL;
    int    ok = fabs(got - want) <= tol;
    printf("  %-40s %s  got %.6f want %.6f\n",
           what, ok ? "ok  " : "FAIL", got, want);
    if (!ok) failures++;
}

/* ------------------------------------------------------------------ */

static size_t render(const bm_voice *v, const char *phonemes,
                     float *out, size_t cap)
{
    bm_frame_gen gen;
    bm_synth     synth;
    bm_frame     f;
    size_t       spf, pos = 0;

    bm_frame_gen_init(&gen, FRAME_HZ, v);
    if (bm_frame_gen_set_phonemes(&gen, phonemes, 0) != BM_OK) return 0;

    bm_synth_init(&synth, FS);
    bm_synth_set_flutter(&synth, v->f0_flutter);
    bm_synth_set_vibrato(&synth, v->vibrato, v->vibrato_rate);
    bm_synth_set_gain(&synth, v->gain);

    spf = (size_t)(FS / FRAME_HZ);
    while (bm_frame_gen_next(&gen, &f) && pos + spf <= cap) {
        size_t i;
        bm_synth_set_frame(&synth, &f);
        for (i = 0; i < spf; i++) out[pos++] = bm_synth_tick(&synth);
    }
    return pos;
}

static void test_retro_golden(void)
{
    static float buf[200000];
    const bm_voice *retro;
    size_t n, i;
    double peak = 0.0, sumsq = 0.0, zc = 0.0;
    double slice[NSLICES];
    int    s;

    printf("BENCmouth Retro golden reference\n");

    retro = bm_voice_preset("retro");
    if (retro == 0) { check(0, "retro preset exists"); return; }

    n = render(retro, REFERENCE_UTTERANCE, buf, sizeof buf / sizeof buf[0]);
    check(n > 0, "reference utterance renders");
    if (n == 0) return;

    for (i = 0; i < n; i++) {
        double y = (double)buf[i];
        double m = fabs(y);
        if (m > peak) peak = m;
        sumsq += y * y;
        if (i > 0 && ((buf[i] >= 0.0f) != (buf[i - 1] >= 0.0f))) zc += 1.0;
    }

    for (s = 0; s < NSLICES; s++) {
        size_t lo = n * (size_t)s / NSLICES;
        size_t hi = n * (size_t)(s + 1) / NSLICES;
        double acc = 0.0;
        for (i = lo; i < hi; i++) acc += (double)buf[i] * (double)buf[i];
        slice[s] = (hi > lo) ? sqrt(acc / (double)(hi - lo)) : 0.0;
    }

    printf("    measured: samples %lu  peak %.6f  rms %.6f  zcr %.6f\n",
           (unsigned long)n, peak, sqrt(sumsq / (double)n), zc / (double)n);
    printf("    slices:");
    for (s = 0; s < NSLICES; s++) printf(" %.6f", slice[s]);
    printf("\n");

    check((size_t)REF_SAMPLES == n, "sample count unchanged");
    check_close(peak, REF_PEAK, "peak amplitude");
    check_close(sqrt(sumsq / (double)n), REF_RMS, "overall RMS");
    check_close_rel(zc / (double)n, REF_ZCR, TOL_ZCR_REL,
                    "zero-crossing rate (brightness)");

    for (s = 0; s < NSLICES; s++) {
        char label[48];
        sprintf(label, "envelope slice %d/%d", s + 1, NSLICES);
        check_close(slice[s], REF_SLICE_RMS[s], label);
    }
}

static void test_presets(void)
{
    const bm_voice *retro, *v;
    int i, n;

    printf("presets\n");

    n = bm_voice_preset_count();
    printf("    %d presets compiled in:", n);
    for (i = 0; i < n; i++) printf(" \"%s\"", bm_voice_preset_at(i)->name);
    printf("\n");

    retro = bm_voice_preset("BENCmouth Retro");
    check(retro != 0, "full name resolves");
    check(bm_voice_preset("retro") == retro, "bare suffix resolves");
    check(bm_voice_preset("BENCMOUTH-RETRO") == retro, "case and punctuation ignored");
    check(bm_voice_preset("nonexistent") == 0, "unknown preset returns NULL");

    check(retro != 0 && retro->coarticulation == 0.0f,
          "Retro has coarticulation off");
    check(retro != 0 && retro->throat == 1.0f && retro->mouth == 1.0f,
          "Retro has a neutral vocal tract");

    /* The default voice may move as naturalness features land. Retro may not.
     * Asserting they have diverged is the point: it proves a feature was added
     * by creating a preset rather than by editing the pinned one. */
    {
        bm_voice d;
        bm_voice_default(&d);
        check(retro != 0 && d.coarticulation > 0.0f &&
              retro->coarticulation == 0.0f,
              "default has naturalness on, Retro does not");
        check(retro != 0 && d.f0_base == retro->f0_base &&
              d.throat == retro->throat && d.mouth == retro->mouth,
              "default is Retro plus naturalness, not a different speaker");
    }

    /* Presets must actually differ from Retro somewhere, or they are
     * decoration. Compared over the whole parameter block, not a hand-picked
     * subset: the default voice shares Retro's tract and pitch exactly and
     * differs only in a naturalness control, which is the intended shape and
     * must not read as a duplicate. Identity is by pointer so this survives
     * presets being reordered. */
    for (i = 0; i < n; i++) {
        v = bm_voice_preset_at(i);
        if (v == retro) continue;
        if (memcmp(&v->f0_base, &retro->f0_base,
                   sizeof(bm_voice) - sizeof(const char *)) == 0) {
            printf("      preset \"%s\" is identical to Retro\n", v->name);
            failures++;
        }
    }
    check(1, "every preset differs from Retro somewhere");
}

static void test_params(void)
{
    bm_voice v;

    printf("voice parameters\n");

    bm_voice_default(&v);

    check(bm_voice_set_param(&v, "throat", 0, 0.8f) == BM_OK, "sets a known key");
    check(v.throat == 0.8f, "value is applied");
    /* A typo in a hand-edited voice file must be reported, not ignored - a
     * silently dropped setting is a voice that mysteriously sounds wrong. */
    check(bm_voice_set_param(&v, "thrat", 0, 0.8f) == BM_ERR_ARG,
          "unknown key is rejected");
    check(bm_voice_set_param(&v, "COARTICULATION", 0, 0.5f) == BM_OK,
          "keys are case-insensitive");

    /* throat governs F1, mouth governs the top, F2 answers to both. */
    bm_voice_default(&v);
    v.throat = 0.8f;
    check(bm_voice_formant_scale(&v, 0) < 0.85f, "throat moves F1");
    check(bm_voice_formant_scale(&v, 4) > 0.99f, "throat leaves F5 alone");

    bm_voice_default(&v);
    v.mouth = 1.2f;
    check(bm_voice_formant_scale(&v, 0) < 1.01f, "mouth leaves F1 alone");
    check(bm_voice_formant_scale(&v, 4) > 1.15f, "mouth moves F5");
    {
        float f2 = bm_voice_formant_scale(&v, 1);
        check(f2 > 1.05f && f2 < 1.2f, "F2 answers to both axes");
    }
}

/* Every tunable field must be reachable by name, or a voice file cannot express
 * it - and a saved voice would silently drop it on the way back in. This is the
 * test that catches "someone added a field and forgot bm_voice_set_param",
 * which would otherwise show up as a preset that quietly stops surviving a
 * save/load cycle. */
static void test_every_field_has_a_key(void)
{
    /* In struct order: the round-trip below indexes the voice positionally, so
     * this list is also an assertion about the layout. */
    static const char *KEYS[] = {
        "f0_base", "f0_range", "f0_flutter", "vibrato", "vibrato_rate",
        "source", "speed",
        "throat", "mouth",
        "breathiness", "tilt", "open_quotient", "whisper", "gain",
        "coarticulation", "prosody", "formant_glide", "bandwidth_track",
        "flatten"
    };
    const int nkeys = (int)(sizeof KEYS / sizeof KEYS[0]);
    int p, k, mismatched = 0;

    printf("voice serialization\n");

    /* Count the tunable fields by measuring from the first to the last, rather
     * than from sizeof(bm_voice). sizeof includes trailing padding: with ten
     * floats after an eight-byte pointer the struct happened to need none, so
     * the naive calculation was right by luck, and adding an eleventh float
     * introduced four bytes of pad and made it report a field that does not
     * exist. Spanning named members is padding-proof. */
    {
        size_t span = offsetof(bm_voice, flatten) + sizeof(float)
                    - offsetof(bm_voice, f0_base);
        size_t float_fields = span / sizeof(float);
        printf("    %d keys for %lu tunable fields\n", nkeys, (unsigned long)float_fields);
        check((size_t)nkeys == float_fields,
              "key count matches the number of tunable fields");
    }

    /* Round-trip each preset through set_param and compare field by field. */
    for (p = 0; p < bm_voice_preset_count(); p++) {
        const bm_voice *src = bm_voice_preset_at(p);
        const float *sf = (const float *)(const void *)&src->f0_base;
        bm_voice dst;
        const float *df;

        bm_voice_default(&dst);
        for (k = 0; k < nkeys; k++) {
            if (bm_voice_set_param(&dst, KEYS[k], 0, sf[k]) != BM_OK) {
                printf("      key rejected: %s\n", KEYS[k]);
                mismatched++;
            }
        }

        df = (const float *)(const void *)&dst.f0_base;
        for (k = 0; k < nkeys; k++) {
            if (df[k] != sf[k]) {
                printf("      %s: field %d (%s) %.6g != %.6g\n",
                       src->name, k, KEYS[k], (double)df[k], (double)sf[k]);
                mismatched++;
            }
        }
    }
    check(mismatched == 0, "every preset survives a set_param round-trip");
}

static void test_coarticulation_is_optional(void)
{
    static float a[200000], b[200000];
    bm_voice va, vb;
    size_t   na, nb, i;
    double   diff = 0.0;

    printf("coarticulation\n");

    bm_voice_default(&va);
    va.coarticulation = 0.0f;
    vb = va;
    vb.coarticulation = 0.8f;

    na = render(&va, REFERENCE_UTTERANCE, a, sizeof a / sizeof a[0]);
    nb = render(&vb, REFERENCE_UTTERANCE, b, sizeof b / sizeof b[0]);

    check(na == nb, "coarticulation does not change timing");
    if (na != nb) return;

    for (i = 0; i < na; i++) diff += fabs((double)a[i] - (double)b[i]);
    diff /= (double)na;

    printf("    mean absolute difference at 0.0 vs 0.8: %.5f\n", diff);
    check(diff > 1e-4, "coarticulation audibly changes the output when on");
}

static void test_formant_glide(void)
{
    static float off[200000], on[200000];
    bm_voice a, b;
    size_t na, nb, i;
    double diff = 0.0;

    printf("formant glide\n");

    bm_voice_default(&a);
    a.formant_glide = 0.0f;
    b = a;
    b.formant_glide = 1.0f;

    /* A diphthong is the longest formant movement in the language, so it is
     * where linear-in-hertz and geometric spacing differ most. */
    na = render(&a, "AY1 AW1 OY1", off, sizeof off / sizeof off[0]);
    nb = render(&b, "AY1 AW1 OY1", on,  sizeof on  / sizeof on[0]);

    check(na == nb && na > 0, "glide does not change timing");
    if (na != nb || na == 0) return;

    for (i = 0; i < na; i++) diff += fabs((double)(off[i] - on[i]));
    diff /= (double)na;

    printf("    mean absolute difference, glide 0 vs 1: %.5f\n", diff);
    check(diff > 1e-4, "geometric spacing audibly changes diphthongs");

    /* And the off setting has to be exactly the old behaviour, not merely
     * close - that is what keeps Retro pinned. */
    check(bm_voice_preset("retro")->formant_glide == 0.0f,
          "Retro has formant_glide off");
}

/* Best normalized autocorrelation over the plausible pitch range: the standard
 * voiced/unvoiced measure. Near 1 for a sustained vowel, near 0 for noise.
 * This is what actually distinguishes whispering from quiet speech - level
 * does not, and neither does spectrum, since a whisper has the same formants.
 *
 * The lag is searched rather than assumed. Pitch declines across an utterance
 * even with prosody off, so correlating at exactly FS/f0_base measures a
 * fundamental the signal has already moved away from and reports a voiced
 * vowel as half unvoiced. The window is one short slice from the middle for the
 * same reason: over a whole utterance the period changes underneath the
 * measurement. */
static double periodicity(const float *x, size_t n)
{
    const size_t WIN = 4096;                  /* ~186 ms at 22050 */
    /* 70..200 Hz. The top of the range is deliberately not 300: a formant is a
     * narrow resonance, so noise driven through one stays correlated for as
     * long as it rings - about 5 ms for a 60 Hz bandwidth - and a lag search
     * that reaches down to 3 ms finds that ringing and calls it a fundamental.
     * A whisper scored 0.42 that way, which is a measurement of the vocal tract
     * rather than of the source. */
    size_t lo = (size_t)(FS / 200.0);
    size_t hi = (size_t)(FS / 70.0);
    size_t start, lag;
    double best = 0.0;

    if (n < WIN + hi) return 0.0;
    start = (n - WIN - hi) / 2;

    for (lag = lo; lag <= hi; lag++) {
        double num = 0.0, ea = 0.0, eb = 0.0;
        size_t i;

        for (i = 0; i < WIN; i++) {
            double a = (double)x[start + i];
            double b = (double)x[start + i + lag];
            num += a * b;
            ea  += a * a;
            eb  += b * b;
        }
        if (ea > 0.0 && eb > 0.0) {
            double r = num / sqrt(ea * eb);
            if (r > best) best = r;
        }
    }
    return best;
}

static void test_whisper(void)
{
    static float voiced[200000], whispered[200000];
    bm_voice v, w;
    size_t   nv, nw;
    double   pv, pw;

    printf("whisper\n");

    bm_voice_default(&v);
    v.f0_flutter = 0.0f;      /* flutter smears the correlation; not the point */
    v.prosody    = 0.0f;
    w = v;
    w.whisper = 1.0f;

    /* [note] pins the pitch absolutely - no declination, no accent. Without it
     * the fundamental slides ~18% across the utterance and the correlation
     * measures the slide rather than the voicing. */
    nv = render(&v, "[note B2] AA1 AA1 AA1", voiced,    sizeof voiced    / sizeof voiced[0]);
    nw = render(&w, "[note B2] AA1 AA1 AA1", whispered, sizeof whispered / sizeof whispered[0]);

    check(nv == nw && nv > 0, "whisper does not change timing");
    if (nv != nw || nv == 0) return;

    pv = periodicity(voiced,    nv);
    pw = periodicity(whispered, nw);
    printf("    periodicity: voiced %.3f, whispered %.3f\n", pv, pw);

    /* The claim being tested is not "it sounds different" but "the fundamental
     * is gone", which is the whole definition of a whisper.
     *
     * The unvoiced floor is around 0.33 rather than 0, and that is the
     * estimator rather than the signal: taking the largest of ~170 lags on a
     * narrowband signal is biased upward, because each lag is a noisy estimate
     * and the maximum of many noisy estimates is not zero. What matters is the
     * gap - 0.99 against 0.33 - so the threshold sits between them with room on
     * both sides rather than at an idealized zero the measurement cannot
     * reach. */
    check(pv > 0.85, "a voiced vowel is periodic at its fundamental");
    check(pw < 0.50, "a whispered vowel is not");

    /* And it must still be a vowel - noise shaped by the formants, not silence
     * and not a hiss. An unshaped result would fail this by being far quieter. */
    {
        size_t i;
        double rms = 0.0;
        for (i = 0; i < nw; i++) rms += (double)whispered[i] * (double)whispered[i];
        rms = sqrt(rms / (double)nw);
        printf("    whispered RMS: %.4f\n", rms);
        check(rms > 0.01, "the whisper is still audible");
    }

    check(bm_voice_preset("retro")->whisper == 0.0f, "Retro does not whisper");
}

/* Goertzel energy at one frequency, in dB. */
static double bin_db(const float *x, size_t n, double hz)
{
    double w = 2.0 * 3.14159265358979 * hz / (double)FS;
    double cf = 2.0 * cos(w), s1 = 0.0, s2 = 0.0;
    size_t i;
    double e;

    for (i = 0; i < n; i++) {
        double s0 = (double)x[i] + cf * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    e = s1 * s1 + s2 * s2 - cf * s1 * s2;
    return 10.0 * log10(e > 1e-9 ? e : 1e-9);
}

/* The excitation source, tested where it can actually be seen: in the spectrum
 * of the source itself, driven at a steady pitch, with no tract in the way. */
static void test_source(void)
{
    static float buf[16384];
    const size_t N = sizeof buf / sizeof buf[0];
    const double f0 = 150.0;
    /* Two ratios a harmonic source cannot produce and a bell must. */
    const double INHARMONIC[2] = { 0.50, 1.19 };
    double rms[3], inh[3][2];
    int    k, j;

    printf("excitation source\n");

    for (k = 0; k < 3; k++) {
        bm_glottis g;
        size_t     i;
        double     sq = 0.0;

        bm_glottis_init(&g, FS);
        bm_glottis_set(&g, (float)f0, 0.5f, 0.0f, 0.0f);
        bm_glottis_set_source(&g, (float)k);

        for (i = 0; i < N; i++) {
            buf[i] = bm_glottis_tick(&g);
            sq += (double)buf[i] * (double)buf[i];
        }
        rms[k] = sqrt(sq / (double)N);
        for (j = 0; j < 2; j++) inh[k][j] = bin_db(buf, N, f0 * INHARMONIC[j]);
    }

    printf("    RMS: folds %.4f  pipe %.4f  bell %.4f\n",
           rms[0], rms[1], rms[2]);
    printf("    at 0.50x f0: %.0f / %.0f / %.0f dB\n",
           inh[0][0], inh[1][0], inh[2][0]);
    printf("    at 1.19x f0: %.0f / %.0f / %.0f dB\n",
           inh[0][1], inh[1][1], inh[2][1]);

    /* A knob that changes the timbre must not change the volume, which is the
     * same rule the effects presets are held to. */
    check(rms[1] > rms[0] * 0.8 && rms[1] < rms[0] * 1.25,
          "the pipe is level-matched to the folds");
    check(rms[2] > rms[0] * 0.8 && rms[2] < rms[0] * 1.25,
          "so is the bell");

    /* The claim being tested is inharmonicity, not difference. A harmonic
     * source has essentially nothing at half the fundamental or at a minor
     * third above it; a bell has both, and that is what a bell *is*. */
    for (j = 0; j < 2; j++) {
        check(inh[2][j] > inh[0][j] + 25.0,
              j == 0 ? "the bell has a hum partial the folds do not"
                     : "and a tierce, which is not a harmonic of anything");
        check(inh[1][j] < inh[0][j] + 15.0,
              j == 0 ? "the pipe stays harmonic at 0.50x"
                     : "the pipe stays harmonic at 1.19x");
    }

    check(bm_voice_preset("retro")->source == 0.0f,
          "Retro is excited by vocal folds and nothing else");
}

/* Intervals between glottal closures, which is the pitch period sample by
 * sample - the only direct way to see what vibrato did. */
static void test_vibrato(void)
{
    bm_glottis g;
    int    i, n = (int)FS;              /* one second, ~5.5 vibrato cycles */
    int    last_start = -1, shortest = 1 << 30, longest = 0;
    float  prev = 0.0f;
    double ratio, expected;
    const float DEPTH = 2.0f;           /* semitones peak, so 4 peak-to-peak */

    printf("vibrato\n");

    bm_glottis_init(&g, FS);
    /* No tilt: the tilt filter is a lowpass and would blur the closure, and the
     * closure is what is being timed. No flutter, for the same reason. */
    bm_glottis_set(&g, 200.0f, 0.5f, 0.0f, 0.0f);
    bm_glottis_set_vibrato(&g, DEPTH, 5.5f);

    for (i = 0; i < n; i++) {
        float y = bm_glottis_tick(&g);
        if (prev == 0.0f && y > 0.0f) {         /* a new pulse begins */
            if (last_start >= 0) {
                int period = i - last_start;
                if (period < shortest) shortest = period;
                if (period > longest)  longest  = period;
            }
            last_start = i;
        }
        prev = y;
    }

    check(longest > 0 && shortest < (1 << 30), "pulses were found");
    if (longest == 0) return;

    ratio    = (double)longest / (double)shortest;
    expected = pow(2.0, 2.0 * (double)DEPTH / 12.0);   /* peak to peak */
    printf("    period %d..%d samples, ratio %.4f (expected %.4f)\n",
           shortest, longest, ratio, expected);

    /* Loose: the period is quantized to whole samples and the extremes are only
     * sampled where a pulse happens to land, so the measured swing is always a
     * little short of the true one. */
    check(ratio > expected * 0.9 && ratio < expected * 1.1,
          "vibrato swings the pitch by the depth it was given");

    /* Off means off, exactly. */
    bm_glottis_init(&g, FS);
    bm_glottis_set(&g, 200.0f, 0.5f, 0.0f, 0.0f);
    bm_glottis_set_vibrato(&g, 0.0f, 5.5f);
    last_start = -1; shortest = 1 << 30; longest = 0; prev = 0.0f;
    for (i = 0; i < n; i++) {
        float y = bm_glottis_tick(&g);
        if (prev == 0.0f && y > 0.0f) {
            if (last_start >= 0) {
                int period = i - last_start;
                if (period < shortest) shortest = period;
                if (period > longest)  longest  = period;
            }
            last_start = i;
        }
        prev = y;
    }
    printf("    with vibrato off: period %d..%d samples\n", shortest, longest);
    check(longest - shortest <= 1, "no vibrato means a steady period");

    check(bm_voice_preset("retro")->vibrato == 0.0f, "Retro has no vibrato");
}

/* Total frames a phoneme string takes, which is how durational emphasis is
 * observed from outside: the same vowels with different stress digits take
 * different amounts of time unless something has flattened them. */
static int frames_for(const bm_voice *v, const char *phonemes)
{
    bm_frame_gen g;
    bm_frame     f;
    int          n = 0;

    bm_frame_gen_init(&g, FRAME_HZ, v);
    if (bm_frame_gen_set_phonemes(&g, phonemes, 0) != BM_OK) return -1;
    while (bm_frame_gen_next(&g, &f)) n++;
    return n;
}

/* Pitch extremes over an utterance. */
static void f0_range_of(const bm_voice *v, const char *phonemes,
                        float *lo, float *hi)
{
    bm_frame_gen g;
    bm_frame     f;

    *lo = 1e9f;
    *hi = -1e9f;
    bm_frame_gen_init(&g, FRAME_HZ, v);
    if (bm_frame_gen_set_phonemes(&g, phonemes, 0) != BM_OK) return;
    while (bm_frame_gen_next(&g, &f)) {
        if (f.f0 <= 0.0f) continue;
        if (f.f0 < *lo) *lo = f.f0;
        if (f.f0 > *hi) *hi = f.f0;
    }
}

static void test_flatten(void)
{
    const char *UTT = "DH IH1 S IH1 Z AH0 T EH1 S T";
    bm_voice v, flat;
    float    lo, hi, flo, fhi;
    int      stressed, unstressed, f_stressed, f_unstressed;

    printf("flatten\n");

    bm_voice_default(&v);
    v.prosody = 0.0f;              /* the older contour, which Monotone uses */
    v.f0_flutter = 0.0f;
    flat = v;
    flat.flatten = 1.0f;

    f0_range_of(&v,    UTT, &lo,  &hi);
    f0_range_of(&flat, UTT, &flo, &fhi);
    printf("    f0 %.1f..%.1f Hz  ->  %.1f..%.1f Hz\n",
           (double)lo, (double)hi, (double)flo, (double)fhi);

    /* The declination and the stressed-syllable bump are both in the older
     * contour, and neither was gated by anything before this parameter. */
    check(hi - lo > 10.0f, "without it the pitch moves across an utterance");
    check(fhi - flo < 0.01f, "with it the pitch is one number throughout");
    check(flo > v.f0_base * 0.98f && flo < v.f0_base * 1.02f,
          "and that number is the voice's own base");

    /* Durational emphasis, observed as the length of the same vowels under
     * different stress digits. */
    stressed   = frames_for(&v, "M IY1 M IY1 M IY1");
    unstressed = frames_for(&v, "M IY0 M IY0 M IY0");
    f_stressed   = frames_for(&flat, "M IY1 M IY1 M IY1");
    f_unstressed = frames_for(&flat, "M IY0 M IY0 M IY0");
    printf("    stressed vs unstressed: %d vs %d frames  ->  %d vs %d\n",
           stressed, unstressed, f_stressed, f_unstressed);

    check(stressed > unstressed, "without it a stressed vowel is longer");
    check(f_stressed == f_unstressed, "with it every vowel takes the same time");

    /* The parameter has to leave a voice that did not ask for it alone, which
     * is the contract every other one here obeys. */
    check(bm_voice_preset("retro")->flatten == 0.0f, "Retro does not flatten");
    check(bm_voice_preset("monotone")->flatten == 1.0f,
          "BENCmouth Monotone does, which is what its name claims");

    /* An absolute note must survive it, or song mode and this parameter would
     * be mutually exclusive for no reason. */
    {
        float nlo, nhi;
        f0_range_of(&flat, "[note A3] AA1 AA1", &nlo, &nhi);
        printf("    [note A3] under flatten: %.1f..%.1f Hz\n",
               (double)nlo, (double)nhi);
        check(nlo > 215.0f && nhi < 225.0f, "an absolute note is exempt");
    }
}

/* Last-frame bandwidth for a phoneme, at a given tracking strength. */
static void bandwidths_for(const char *ph, float track, float *f1, float *b1)
{
    bm_frame_gen g;
    bm_voice     v;
    bm_frame     f;
    int          any = 0;

    bm_voice_default(&v);
    v.bandwidth_track = track;
    v.coarticulation = 0.0f;    /* keep the formant on its table value */
    bm_frame_gen_init(&g, FRAME_HZ, &v);
    if (bm_frame_gen_set_phonemes(&g, ph, 0) != BM_OK) { *f1 = *b1 = 0.0f; return; }
    while (bm_frame_gen_next(&g, &f)) any = 1;
    *f1 = any ? f.freq[0] : 0.0f;
    *b1 = any ? f.bw[0] : 0.0f;
}

static void test_bandwidth_tracking(void)
{
    float fi, bi, fa, ba, b_off;

    printf("bandwidth tracking\n");

    bandwidths_for("IY1", 0.0f, &fi, &b_off);
    check(b_off == 60.0f, "off, every vowel gets the table's 60 Hz first formant");

    bandwidths_for("IY1", 1.0f, &fi, &bi);
    bandwidths_for("AA1", 1.0f, &fa, &ba);

    printf("    /i/ F1 %.0f -> B1 %.1f Hz   (measured speech: ~45)\n",
           (double)fi, (double)bi);
    printf("    /a/ F1 %.0f -> B1 %.1f Hz   (measured speech: ~90)\n",
           (double)fa, (double)ba);

    check(bi < b_off && ba > b_off,
          "a low first formant narrows, a high one widens");
    check(bi > 30.0f && bi < 55.0f, "/i/ B1 is near the measured value");
    check(ba > 65.0f && ba < 100.0f, "/a/ B1 is near the measured value");
    check(bm_voice_preset("retro")->bandwidth_track == 0.0f,
          "Retro has bandwidth tracking off");
}

static void test_random_voices(void)
{
    bm_voice v, w;
    int i, hot = 0;

    printf("random voices\n");

    bm_voice_random(&v, 12345u);
    bm_voice_random(&w, 12345u);
    check(memcmp(&v.f0_base, &w.f0_base,
                 sizeof(bm_voice) - sizeof(const char *)) == 0,
          "the same seed gives the same voice");

    bm_voice_random(&w, 12346u);
    check(memcmp(&v.f0_base, &w.f0_base,
                 sizeof(bm_voice) - sizeof(const char *)) != 0,
          "an adjacent seed gives a different one");

    /* Every draw has to be usable. A generator that produces a voice which
     * clips, or one with a nonsensical vocal tract, is not an exploration tool
     * - it is a source of false negatives while hunting for good presets. */
    for (i = 0; i < 400; i++) {
        bm_voice_random(&v, (uint32_t)(i * 7919 + 1));
        if (v.f0_base < 60.0f || v.f0_base > 260.0f) { check(0, "f0 in range"); return; }
        if (v.throat < 0.5f || v.throat > 1.5f)      { check(0, "throat in range"); return; }
        if (v.mouth  < 0.5f || v.mouth  > 1.5f)      { check(0, "mouth in range"); return; }
        if (v.speed  < 0.5f || v.speed  > 2.0f)      { check(0, "speed in range"); return; }
        if (v.gain   <= 0.0f || v.gain  > 1.0f)      { check(0, "gain in range"); return; }
        /* Low flutter means peaks stack up, so the trim must follow it down. */
        if (v.f0_flutter < 0.2f && v.gain > 0.9f) hot++;
    }
    check(1, "400 seeds all produce plausible voices");
    check(hot == 0, "low-flutter voices get their gain trimmed");
}

/* No preset may surge past the limiter at a common sample rate. A nasal's
 * zero used to jump to its new place at the frame boundary, and the jump
 * stepped the output by however much the old and new weights disagreed about
 * the last three samples: a click, which the first formant rang with. Its size
 * depended on where frame boundaries fell in the glottal cycle, so it came and
 * went with the sample rate - Duchess reached 1.55 on "brown" at 22050 and
 * 1.23 at 44100, and Bright and Grizzled had smaller ones - while every frame
 * of the voice itself was well inside the limiter. The text goes through the
 * rules rather than the dictionary so that the phonemes, and so the result, do
 * not depend on whether a dictionary was compiled in. */
static void test_no_preset_surges_at_any_rate(void)
{
    static const uint32_t RATES[] = { 22050u, 44100u, 48000u };
    static bm_sample buf[48000 * 8];
    static bm_engine_storage storage;
    int    k, bad = 0;
    size_t r;

    printf("every preset at 22050, 44100 and 48000 Hz\n");
    for (k = 0; k < bm_voice_preset_count(); k++) {
        const bm_voice *v = bm_voice_preset_at(k);
        for (r = 0; r < sizeof RATES / sizeof RATES[0]; r++) {
            bm_config  cfg;
            bm_engine *e = 0;
            size_t     got = 0, n, i;
            double     peak = 0.0;

            bm_config_default(&cfg);
            cfg.voice = *v;
            cfg.sample_rate = RATES[r];
            cfg.use_dict = 0;
            if (bm_engine_init(&storage, &cfg, &e) != BM_OK ||
                bm_speak_text(e, "The quick brown fox jumps over the lazy dog.", 0)
                    != BM_OK) {
                bad++;
                continue;
            }
            while ((n = bm_read(e, buf + got, sizeof buf / sizeof buf[0] - got)) > 0) {
                got += n;
            }
            for (i = 0; i < got; i++) {
#if BM_SAMPLE_FLOAT
                double m = fabs((double)buf[i]);
#else
                double m = fabs((double)buf[i]) / 32767.0;
#endif
                if (m > peak) peak = m;
            }
            if (peak >= 0.85) {
                printf("    %-20s %5u Hz  peak %.3f\n", v->name ? v->name : "?",
                       (unsigned)RATES[r], peak);
                bad++;
            }
        }
    }
    check(bad == 0, "no preset reaches the limiter (0.85) at any of them");
}

int main(void)
{
    printf("\nBENCmouth voice tests\n\n");
    test_formant_glide();
    test_bandwidth_tracking();
    test_source();
    test_flatten();
    test_whisper();
    test_vibrato();
    test_random_voices();
    test_presets();
    test_params();
    test_every_field_has_a_key();
    test_coarticulation_is_optional();
    test_retro_golden();
    test_no_preset_surges_at_any_rate();
    printf("\n%s (%d failure%s)\n\n",
           failures ? "FAILED" : "all passed",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
