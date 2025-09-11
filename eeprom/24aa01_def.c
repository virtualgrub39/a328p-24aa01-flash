#include "../eeprom.h"

const struct eeprom_definition aa01_def = { .name = "24aa01",
                                            .capacity_bytes = 128,
                                            .address_width_bytes = 1,
                                            .page_write_time_ms = 3,
                                            .page_size_bytes = 8,
                                            .wp_present = 1,
                                            .wp_active_high = 0 };
