/*
 * Project IGI - VM: script categories, their automatic detection and the
 * runtime section kind (presentation) each category selects.
 */
#ifndef IGI1VM_GTK_SCRIPT_TYPES_H
#define IGI1VM_GTK_SCRIPT_TYPES_H

typedef struct IgiScriptType {
    const char *label;
    const char *kind;
    const char *presentation;
} IgiScriptType;

int igi_script_type_count(void);
const IgiScriptType *igi_script_type_at(int index);
int igi_script_type_for_path(const char *path);
int igi_script_type_for_kind(const char *kind);

/* The weapon id a weapon definition script declares: the first argument of
 * its DefineWeaponType(...) call (DefineWeaponType(3, "WEAPON_ID_DESERTEAGLE",
 * ...)).  Returns 1 and writes the id when the script text declares one. */
int igi_script_weapon_id(const char *text, int *weapon_id);
int igi_script_kind_count(void);
const char *igi_script_kind_at(int index);

#endif
