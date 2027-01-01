/*
 * igi1vm - the Game Runtime engine carried in the same binary as the QVM
 * toolchain.
 *
 * The engine is the heaven-hm/project-igi-reversed submodule at
 * extern/igi-engine, built and linked into igi1vm by build.sh.  Its entry
 * point is the engine's runtime/src/main.c compiled with `main` renamed to
 * igi_engine_main, so the one igi1vm main() hands a Game Runtime command line
 * straight over to it.
 */
#ifndef IGI1VM_ENGINE_H
#define IGI1VM_ENGINE_H

/* The Game Runtime engine's main(): the lifecycle commands (start, ps, stop,
 * restart, pause, resume, runtime list, --list-viewer), the internal
 * __runtime-run child and the viewer runs (--viewer <name>, --runtime). */
int igi_engine_main(int argc, char **argv);

/* 1 when argv is a Game Runtime command line the engine owns, 0 for the QVM
 * toolchain's own commands. */
int igi1vm_engine_command(int argc, char *const *argv);

/* Runs the engine for a Game Runtime command line; the working directory's
 * igi1vm.ini is passed as --ini when the command names neither --ini nor
 * IGI1VM_INI, so one file drives both halves. */
int igi1vm_engine_run(int argc, char **argv);

#endif
