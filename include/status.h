#ifndef STATUS_H
#define STATUS_H

/*
 * status: progress lines and fatal errors, on stderr.
 *
 *     status_begin("Creating vault");   Creating vault: ...
 *     ...work...
 *     status_ok();                      Creating vault: OK      (green, same line)
 *
 * If the work panics instead, the line becomes "Creating vault: ERROR" (red) and the
 * reason follows on the next line. Colour is used only when stderr is a terminal and
 * NO_COLOR is unset. Never prompt between status_begin and status_ok.
 */

/* status_begin - start a step. A step still open is closed as OK first. */
void status_begin(const char* label);

/* status_ok - finish the open step as OK. Does nothing if none is open. */
void status_ok(void);

/*
 * panic - print "passman: msg" in red and exit(1).
 *
 * Marks any open step as ERROR first. Wipe secrets before calling: exit() does not.
 */
_Noreturn void panic(const char* msg);

/*
 * panic2 - same as panic, printing "passman: what: why".
 *
 * Example:
 *     panic2(path, file_write_str(w));    passman: /home/me/.passman/bank: could not sync to disk
 */
_Noreturn void panic2(const char* what, const char* why);

#endif
