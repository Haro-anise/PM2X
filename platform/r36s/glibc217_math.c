/*
 * Arm's newer cross sysroot selects AArch64 libm symbols versioned after
 * GLIBC_2.17. ArkOS targets the older
 * GLIBC_2.17 math ABI. These wrappers bind the same libm implementations at
 * that compatible symbol version.
 */
extern double r36s_exp_217(double);
extern double r36s_exp2_217(double);
extern double r36s_log_217(double);
extern double r36s_pow_217(double, double);
extern float r36s_powf_217(float, float);

__asm__(".symver r36s_exp_217,exp@GLIBC_2.17");
__asm__(".symver r36s_exp2_217,exp2@GLIBC_2.17");
__asm__(".symver r36s_log_217,log@GLIBC_2.17");
__asm__(".symver r36s_pow_217,pow@GLIBC_2.17");
__asm__(".symver r36s_powf_217,powf@GLIBC_2.17");

__attribute__((noinline)) double __wrap_exp(double value) {
    return r36s_exp_217(value);
}
__attribute__((noinline)) double __wrap_exp2(double value) {
    return r36s_exp2_217(value);
}
__attribute__((noinline)) double __wrap_log(double value) {
    return r36s_log_217(value);
}
__attribute__((noinline)) double __wrap_pow(double base, double exponent) {
    return r36s_pow_217(base, exponent);
}
__attribute__((noinline)) float __wrap_powf(float base, float exponent) {
    return r36s_powf_217(base, exponent);
}
