/* Print the x86 CPUID features relevant to the OpenSSL/TCG issue (see docs/evidence/phase-b-qnx-boot.md). */
#include <cpuid.h>
#include <stdio.h>
int main(void)
{
    unsigned a = 0, b = 0, c = 0, d = 0;
    __get_cpuid(1, &a, &b, &c, &d);
    int avx = (c >> 28) & 1, aes = (c >> 25) & 1;
    __get_cpuid_count(7, 0, &a, &b, &c, &d);
    printf("avx=%d aesni=%d avx2=%d bmi1=%d bmi2=%d adx=%d sha=%d avx512f=%d\n",
           avx, aes, (b >> 5) & 1, (b >> 3) & 1, (b >> 8) & 1, (b >> 19) & 1, (b >> 29) & 1, (b >> 16) & 1);
    return 0;
}
