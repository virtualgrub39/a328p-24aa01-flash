#include "eeprom_defs.h"

#include "./24aa01_def.c"

const struct eeprom_definition eeprom_defs[] =
{
    aa01_def,
};

const size_t eeprom_defs_count = sizeof(eeprom_defs)/sizeof(eeprom_defs[0]);
