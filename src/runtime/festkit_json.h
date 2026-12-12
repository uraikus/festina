/* The json kit: writing things and groups as JSON (specification.md 3.21
 * and 3.27). It builds on libfestrt, and compiled code calls it only when
 * a program turns a thing or a group into text. */
#ifndef FESTKIT_JSON_H
#define FESTKIT_JSON_H

#include "festrt.h"

/* Writes the group as a compact JSON array, at the end of `text`. */
void festkit_json_group(const FestGroup *group, FestText *text);

/* ---- What compiled code calls ---- */

/* `print <group>`: the array, on one line. */
void festkit_json_print_group(const FestGroup *group);

#endif
