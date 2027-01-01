/*
 * Host answers for the game's application-context getters.
 *
 * Script_Load asks the application context whether scripts should be compiled
 * and whether only QVM images are wanted.  The standalone tool has no
 * application configuration, so both answer the default: off.
 */

int AppContext_GetCompileScripts(void)
{
    return 0;
}

int AppContext_GetQvmOnly(void)
{
    return 0;
}
