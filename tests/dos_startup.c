/* Linked into every suite in a DJGPP build only (CMakeLists.txt).
   _CRT0_FLAG_LOCK_MEMORY: every page present from the start, or 86Box can
   return from an INT with the stack moved, depending on the binary's
   layout; the reason is beside the same line in
   template/platform/dos/main_dos.c. <crt0.h> hides all of itself under strict
   C99, hence the number. */
int _crt0_startup_flags = 0x1000;
