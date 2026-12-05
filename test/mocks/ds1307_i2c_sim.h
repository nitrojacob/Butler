#ifndef DS1307_I2C_SIM_H
#define DS1307_I2C_SIM_H

#include <stdint.h>
#include <stdbool.h>

void ds1307_sim_reset(void);
void ds1307_sim_set_present(bool present);
void ds1307_sim_set_regs(const uint8_t regs[8]);
void ds1307_sim_get_regs(uint8_t regs[8]);
void ds1307_sim_fail_next_write(bool fail);
void ds1307_sim_fail_next_read(bool fail);
int ds1307_sim_get_write_count(void);
int ds1307_sim_get_read_count(void);
int ds1307_sim_get_xfer_count(void);
bool ds1307_sim_esp32_init_ok(void);

#endif /* DS1307_I2C_SIM_H */
