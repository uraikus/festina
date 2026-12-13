/* The json kit: writing things and groups as JSON (specification.md 3.21
 * and 3.27). It builds on libfestrt, and compiled code calls it only when
 * a program turns a thing or a group into text. */
#ifndef FESTKIT_JSON_H
#define FESTKIT_JSON_H

#include "festrt.h"

/* Writes the group as a compact JSON array, at the end of `text`. */
void festkit_json_group(const FestGroup *group, FestText *text);

/* Writes the thing as a compact JSON object, its properties in the order
 * they were first set; a thing that isn't there is `{}`. */
void festkit_json_thing(const FestThing *thing, FestText *text);

/* ---- What compiled code calls ---- */

/* `print <thing>`: the object, on one line. */
void festkit_json_print_thing(const FestThing *thing);


/* `print <group>`: the array, on one line. */
void festkit_json_print_group(const FestGroup *group);

#endif
