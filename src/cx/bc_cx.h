/* bc_cx.h - BoingCast as a commodity with an ARexx port (AmigaOS only).
 * One call and the whole show is on: Exchange entry, ARexx port, GUI and
 * stream all hang off this single entry point. */
#ifndef BC_CX_H
#define BC_CX_H

/* argc/argv straight from main() (argc 0: launched from Workbench). */
int bc_cx_run(int argc, char **argv);

#endif
