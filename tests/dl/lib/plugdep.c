/* Finds plug_only_here only if plug.so was opened with RTLD_GLOBAL */
int plug_only_here(void);

int plugdep(void)
{
    return plug_only_here() + 1;
}
