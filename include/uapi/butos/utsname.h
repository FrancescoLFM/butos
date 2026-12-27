#ifndef _BUTOS_UTSNAME_H
#define _BUTOS_UTSNAME_H

#define BUTOS_UTS_LEN   65

struct utsname {
    char sysname[BUTOS_UTS_LEN];
    char nodename[BUTOS_UTS_LEN];
    char release[BUTOS_UTS_LEN];
    char version[BUTOS_UTS_LEN];
    char machine[BUTOS_UTS_LEN];
};

#endif
