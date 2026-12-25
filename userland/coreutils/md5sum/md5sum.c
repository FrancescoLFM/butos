/* md5sum [-c] [file...]: MD5 digests (see ../lib/sum.c) */
#include "cu.h"

int main(int argc, char *argv[])
{
    return cu_sum_main(argc, argv, CU_MD5);
}
