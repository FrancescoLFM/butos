/* <fenv.h> for the x87 FPU */

#include <fenv.h>

static unsigned short get_cw(void)
{
    unsigned short cw;
    __asm__ __volatile__ ("fnstcw %0" : "=m"(cw));
    return cw;
}

static void set_cw(unsigned short cw)
{
    __asm__ __volatile__ ("fldcw %0" : : "m"(cw));
}

static unsigned short get_sw(void)
{
    unsigned short sw;
    __asm__ __volatile__ ("fnstsw %0" : "=m"(sw));
    return sw;
}

int feclearexcept(int e)
{
    fenv_t env;

    e &= FE_ALL_EXCEPT;
    if (!e)
        return 0;
    __asm__ __volatile__ ("fnstenv %0" : "=m"(env));
    env.__status_word &= (unsigned short) ~e;
    __asm__ __volatile__ ("fldenv %0" : : "m"(env));
    return 0;
}

int feraiseexcept(int e)
{
    fenv_t env;

    e &= FE_ALL_EXCEPT;
    __asm__ __volatile__ ("fnstenv %0" : "=m"(env));
    env.__status_word |= (unsigned short) e;
    __asm__ __volatile__ ("fldenv %0; fwait" : : "m"(env));
    return 0;
}

int fetestexcept(int e)
{
    return get_sw() & e & FE_ALL_EXCEPT;
}

int fegetexceptflag(fexcept_t *f, int e)
{
    *f = (fexcept_t) (get_sw() & e & FE_ALL_EXCEPT);
    return 0;
}

int fesetexceptflag(const fexcept_t *f, int e)
{
    feclearexcept(e);
    return feraiseexcept(*f & e);
}

int fegetround(void)
{
    return get_cw() & 0xc00;
}

int fesetround(int r)
{
    if (r & ~0xc00)
        return -1;
    set_cw((unsigned short) ((get_cw() & ~0xc00) | r));
    return 0;
}

int fegetenv(fenv_t *env)
{
    __asm__ __volatile__ ("fnstenv %0; fldenv %0" : "=m"(*env));
    return 0;
}

int fesetenv(const fenv_t *env)
{
    if (env == FE_DFL_ENV) {
        __asm__ __volatile__ ("fninit");
        return 0;
    }
    __asm__ __volatile__ ("fldenv %0" : : "m"(*env));
    return 0;
}

int feholdexcept(fenv_t *env)
{
    fegetenv(env);
    __asm__ __volatile__ ("fnclex");
    return 0;
}

int feupdateenv(const fenv_t *env)
{
    int e = fetestexcept(FE_ALL_EXCEPT);
    fesetenv(env);
    return feraiseexcept(e);
}
