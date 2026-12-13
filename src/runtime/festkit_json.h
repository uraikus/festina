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

/* Reads JSON (specification.md 3.21). An object becomes a thing and a
 * list a group; a string is text, true and false booleans, and a number
 * an integer when it is whole and fits in 64 bits, and a decimal
 * otherwise. A null property is left out. Text that isn't JSON, a null in
 * a list, and a list of more than one type stop the program. */

/* ---- What compiled code calls ---- */

/* `set <thing> from <text>`: the slot holds a new thing read from an object. */
void festkit_json_to_thing(const char *data, uint64_t length, FestThing **slot,
                           uint32_t location);
/* `set <group> from <text>`: the group, which keeps the type it holds, is
 * filled from a list of that type. */
void festkit_json_to_group(const char *data, uint64_t length, FestGroup *group,
                           uint32_t location);
/* `set <thing> from <name> of <thing>` and the same for a group: a
 * property that holds one is taken as libfestrt takes it, and one that
 * holds text is read as JSON. */
void festkit_json_get_thing(const FestThing *thing, const char *name, uint64_t name_length,
                            FestThing **slot, uint32_t location);
void festkit_json_get_group(const FestThing *thing, const char *name, uint64_t name_length,
                            FestGroup *group, uint32_t location);
/* `set <text> from <thing>` and `from <group>`: the JSON `print` writes. */
void festkit_json_from_thing(const FestThing *thing, FestText *into);
void festkit_json_from_group(const FestGroup *group, FestText *into);


/* `print <thing>`: the object, on one line. */
void festkit_json_print_thing(const FestThing *thing);


/* `print <group>`: the array, on one line. */
void festkit_json_print_group(const FestGroup *group);

#endif
