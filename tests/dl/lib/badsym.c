extern int nobody_has_this(void);

int badsym(void)
{
    return nobody_has_this();
}
