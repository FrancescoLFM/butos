/* sha256sum [-c] [file...]: SHA-256 digests (see ../lib/sum.c) */
#include "cu.h"

int main(int argc, char *argv[])
{
    return cu_sum_main(argc, argv, CU_SHA256);
}
