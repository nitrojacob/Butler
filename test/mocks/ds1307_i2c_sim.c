#include "ds1307_i2c_sim.h"
#include <driver/i2c.h>
#define MOCK_HAS_ESP8266_I2C_H
#include "esp32_inc/driver/i2c_master.h"
#include <stdlib.h>
#include <string.h>

#define DS1307_ADDR_7BIT 0x68
#define SIM_MAX_OPS 64

typedef enum {
    SIM_OP_START,
    SIM_OP_WRITE,
    SIM_OP_READ,
    SIM_OP_STOP
} sim_op_type_t;

typedef struct {
    sim_op_type_t type;
    uint8_t data[32];
    size_t len;
    uint8_t *read_dst;
} sim_op_t;

struct sim_cmd_list {
    sim_op_t ops[SIM_MAX_OPS];
    size_t count;
};

struct i2c_master_bus_t {
    int port;
};

struct i2c_master_dev_t {
    uint16_t addr;
};

static struct {
    uint8_t regs[8];
    bool present;
    bool fail_next_write;
    bool fail_next_read;
    int write_count;
    int read_count;
    int xfer_count;
    bool esp32_init_ok;
} sim = {
    .regs = {0x80, 0x00, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00},
    .present = true,
    .fail_next_write = false,
    .fail_next_read = false,
    .write_count = 0,
    .read_count = 0,
    .xfer_count = 0,
    .esp32_init_ok = false,
};

void ds1307_sim_reset(void)
{
    static const uint8_t defaults[8] = {0x80, 0x00, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00};
    memcpy(sim.regs, defaults, sizeof(sim.regs));
    sim.present = true;
    sim.fail_next_write = false;
    sim.fail_next_read = false;
    sim.write_count = 0;
    sim.read_count = 0;
    sim.xfer_count = 0;
    sim.esp32_init_ok = false;
}

void ds1307_sim_set_present(bool present)
{
    sim.present = present;
}

void ds1307_sim_set_regs(const uint8_t regs[8])
{
    memcpy(sim.regs, regs, sizeof(sim.regs));
}

void ds1307_sim_get_regs(uint8_t regs[8])
{
    memcpy(regs, sim.regs, sizeof(sim.regs));
}

void ds1307_sim_fail_next_write(bool fail)
{
    sim.fail_next_write = fail;
}

void ds1307_sim_fail_next_read(bool fail)
{
    sim.fail_next_read = fail;
}

int ds1307_sim_get_write_count(void)
{
    return sim.write_count;
}

int ds1307_sim_get_read_count(void)
{
    return sim.read_count;
}

int ds1307_sim_get_xfer_count(void)
{
    return sim.xfer_count;
}

bool ds1307_sim_esp32_init_ok(void)
{
    return sim.esp32_init_ok;
}

/* ---------------- ESP8266 I2C Driver Mock ---------------- */

esp_err_t i2c_driver_install(i2c_port_t i2c_num, i2c_mode_t mode)
{
    (void)i2c_num;
    (void)mode;
    return ESP_OK;
}

esp_err_t i2c_param_config(i2c_port_t i2c_num, const i2c_config_t *i2c_conf)
{
    (void)i2c_num;
    (void)i2c_conf;
    return ESP_OK;
}

i2c_cmd_handle_t i2c_cmd_link_create(void)
{
    struct sim_cmd_list *list = calloc(1, sizeof(struct sim_cmd_list));
    return (i2c_cmd_handle_t)list;
}

void i2c_cmd_link_delete(i2c_cmd_handle_t cmd_handle)
{
    free(cmd_handle);
}

esp_err_t i2c_master_start(i2c_cmd_handle_t cmd_handle)
{
    struct sim_cmd_list *list = (struct sim_cmd_list *)cmd_handle;
    if (!list || list->count >= SIM_MAX_OPS) return ESP_FAIL;
    list->ops[list->count++].type = SIM_OP_START;
    return ESP_OK;
}

esp_err_t i2c_master_stop(i2c_cmd_handle_t cmd_handle)
{
    struct sim_cmd_list *list = (struct sim_cmd_list *)cmd_handle;
    if (!list || list->count >= SIM_MAX_OPS) return ESP_FAIL;
    list->ops[list->count++].type = SIM_OP_STOP;
    return ESP_OK;
}

esp_err_t i2c_master_write_byte(i2c_cmd_handle_t cmd_handle, uint8_t data, bool ack_en)
{
    (void)ack_en;
    struct sim_cmd_list *list = (struct sim_cmd_list *)cmd_handle;
    if (!list || list->count >= SIM_MAX_OPS) return ESP_FAIL;
    sim_op_t *op = &list->ops[list->count++];
    op->type = SIM_OP_WRITE;
    op->data[0] = data;
    op->len = 1;
    return ESP_OK;
}

esp_err_t i2c_master_write(i2c_cmd_handle_t cmd_handle, uint8_t *data, size_t data_len, bool ack_en)
{
    (void)ack_en;
    struct sim_cmd_list *list = (struct sim_cmd_list *)cmd_handle;
    if (!list || list->count >= SIM_MAX_OPS || data_len > sizeof(list->ops[0].data)) return ESP_FAIL;
    sim_op_t *op = &list->ops[list->count++];
    op->type = SIM_OP_WRITE;
    memcpy(op->data, data, data_len);
    op->len = data_len;
    return ESP_OK;
}

esp_err_t i2c_master_read_byte(i2c_cmd_handle_t cmd_handle, uint8_t *data, i2c_ack_type_t ack)
{
    (void)ack;
    return i2c_master_read(cmd_handle, data, 1, ack);
}

esp_err_t i2c_master_read(i2c_cmd_handle_t cmd_handle, uint8_t *data, size_t data_len, i2c_ack_type_t ack)
{
    (void)ack;
    struct sim_cmd_list *list = (struct sim_cmd_list *)cmd_handle;
    if (!list || list->count >= SIM_MAX_OPS) return ESP_FAIL;
    sim_op_t *op = &list->ops[list->count++];
    op->type = SIM_OP_READ;
    op->read_dst = data;
    op->len = data_len;
    return ESP_OK;
}

esp_err_t i2c_master_cmd_begin(i2c_port_t i2c_num, i2c_cmd_handle_t cmd_handle, TickType_t ticks_to_wait)
{
    (void)i2c_num;
    (void)ticks_to_wait;
    struct sim_cmd_list *list = (struct sim_cmd_list *)cmd_handle;
    if (!list) return ESP_ERR_INVALID_ARG;
    sim.xfer_count++;
    if (!sim.present) return ESP_FAIL;

    bool expect_addr = false;
    bool addr_ok = false;
    bool is_read_dir = false;
    bool have_reg_ptr = false;
    uint8_t reg_ptr = 0;

    for (size_t i = 0; i < list->count; i++) {
        sim_op_t *op = &list->ops[i];
        if (op->type == SIM_OP_START) {
            expect_addr = true;
            addr_ok = false;
            is_read_dir = false;
        } else if (op->type == SIM_OP_STOP) {
            expect_addr = false;
            addr_ok = false;
            is_read_dir = false;
        } else if (op->type == SIM_OP_WRITE) {
            size_t idx = 0;
            if (expect_addr) {
                if (op->len < 1) return ESP_FAIL;
                uint8_t addr_byte = op->data[0];
                if ((addr_byte >> 1) != DS1307_ADDR_7BIT) {
                    return ESP_FAIL;
                }
                addr_ok = true;
                is_read_dir = ((addr_byte & 0x01) != 0);
                expect_addr = false;
                if (!is_read_dir) {
                    have_reg_ptr = false;
                }
                idx = 1;
            }
            if (!addr_ok) return ESP_FAIL;
            if (is_read_dir && idx < op->len) {
                return ESP_FAIL;
            }
            if (!is_read_dir && idx < op->len && !have_reg_ptr) {
                reg_ptr = op->data[idx++];
                have_reg_ptr = true;
            }
            if (!is_read_dir && idx < op->len) {
                if (sim.fail_next_write) {
                    sim.fail_next_write = false;
                    return ESP_FAIL;
                }
                while (idx < op->len) {
                    if (reg_ptr < 8) {
                        sim.regs[reg_ptr] = op->data[idx];
                    }
                    reg_ptr++;
                    idx++;
                }
                sim.write_count++;
            }
        } else if (op->type == SIM_OP_READ) {
            if (!addr_ok || !is_read_dir) {
                return ESP_FAIL;
            }
            if (sim.fail_next_read) {
                sim.fail_next_read = false;
                return ESP_FAIL;
            }
            for (size_t k = 0; k < op->len; k++) {
                op->read_dst[k] = (reg_ptr < 8) ? sim.regs[reg_ptr] : 0xFF;
                reg_ptr++;
            }
            sim.read_count++;
        }
    }
    return ESP_OK;
}

/* ---------------- ESP32 I2C Master Driver Mock ---------------- */

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *bus_config, i2c_master_bus_handle_t *ret_bus_handle)
{
    if (!bus_config || !ret_bus_handle) {
        sim.esp32_init_ok = false;
        return ESP_ERR_INVALID_ARG;
    }
    if (bus_config->clk_source != I2C_CLK_SRC_DEFAULT) {
        sim.esp32_init_ok = false;
        return ESP_ERR_INVALID_ARG;
    }
    struct i2c_master_bus_t *bus = calloc(1, sizeof(struct i2c_master_bus_t));
    if (!bus) return ESP_ERR_NO_MEM;
    bus->port = bus_config->i2c_port;
    *ret_bus_handle = bus;
    sim.esp32_init_ok = true;
    return ESP_OK;
}

esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus_handle)
{
    free(bus_handle);
    return ESP_OK;
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus_handle, const i2c_device_config_t *dev_config, i2c_master_dev_handle_t *ret_handle)
{
    if (!bus_handle || !dev_config || !ret_handle) return ESP_ERR_INVALID_ARG;
    if (dev_config->dev_addr_length != I2C_ADDR_BIT_LEN_7) return ESP_ERR_INVALID_ARG;
    struct i2c_master_dev_t *dev = calloc(1, sizeof(struct i2c_master_dev_t));
    if (!dev) return ESP_ERR_NO_MEM;
    dev->addr = dev_config->device_address;
    *ret_handle = dev;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t handle)
{
    free(handle);
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t i2c_dev, const uint8_t *write_buffer, size_t write_size, int xfer_timeout_ms)
{
    (void)xfer_timeout_ms;
    if (!i2c_dev || !write_buffer || write_size == 0) return ESP_ERR_INVALID_ARG;
    sim.xfer_count++;
    if (!sim.present || i2c_dev->addr != DS1307_ADDR_7BIT) return ESP_FAIL;
    if (sim.fail_next_write) {
        sim.fail_next_write = false;
        return ESP_FAIL;
    }
    uint8_t reg_ptr = write_buffer[0];
    for (size_t i = 1; i < write_size; i++) {
        if (reg_ptr < 8) {
            sim.regs[reg_ptr] = write_buffer[i];
        }
        reg_ptr++;
    }
    if (write_size > 1) {
        sim.write_count++;
    }
    return ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t i2c_dev, const uint8_t *write_buffer, size_t write_size, uint8_t *read_buffer, size_t read_size, int xfer_timeout_ms)
{
    (void)xfer_timeout_ms;
    if (!i2c_dev || !write_buffer || write_size == 0 || !read_buffer || read_size == 0) return ESP_ERR_INVALID_ARG;
    sim.xfer_count++;
    if (!sim.present || i2c_dev->addr != DS1307_ADDR_7BIT) return ESP_FAIL;
    if (sim.fail_next_read) {
        sim.fail_next_read = false;
        return ESP_FAIL;
    }
    uint8_t reg_ptr = write_buffer[0];
    for (size_t i = 0; i < read_size; i++) {
        read_buffer[i] = (reg_ptr < 8) ? sim.regs[reg_ptr] : 0xFF;
        reg_ptr++;
    }
    sim.read_count++;
    return ESP_OK;
}
