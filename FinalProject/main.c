#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/i2c.h"
#include "hardware/pio.h"
#include "hardware/clocks.h"
#include "hardware/pio_instructions.h"
#include "hardware/adc.h"
#include "audio_i2s.pio.h"
#include "audio_fsm.h"
#include "knob_fsm.h"
#include "system_state.h"
#include "display_fsm.h"
#include "TFTMaster.h"

#define WM8960_ADDR 0x1A
#define SAMPLE_RATE 48000
#define SDA_PIN 4 // serial data
#define SCL_PIN 5 // serial clock
#define BCLK_PIN 10 // audio bit clock
#define LRCLK_PIN 11 // left-right channel clock
#define DATA_PIN 12 // digital audio data
#define AUDIO_INPUT_PIN 26 // audio input pin
#define AUDIO_ADC_CHANNEL 0

// Write to WM8960
static void wm_write(uint8_t reg, uint16_t val) {
    uint8_t data[2] = {(uint8_t)((reg << 1) | ((val >> 8) & 1)),(uint8_t)(val & 0xFF)};
    i2c_write_timeout_us(i2c0, WM8960_ADDR, data, 2, false, 100000);
}

// Initialize audio codec
static void wm_init(void) {
    wm_write(15, 0x000);
    sleep_ms(20);
    wm_write(25, 0x1C0);
    sleep_ms(100);
    wm_write(25, 0x0C0);
    wm_write(52, 0x038);
    wm_write(53, 0x031);
    wm_write(54, 0x026);
    wm_write(55, 0x0E8);
    wm_write(26, 0x001);
    sleep_ms(15);
    wm_write(4, 0x005);
    wm_write(7, 0x002);
    wm_write(8, 0x1C0);
    wm_write(5, 0x000);
    wm_write(10, 0x0FF);
    wm_write(11, 0x1FF);
    wm_write(34, 0x100);
    wm_write(37, 0x100);
    wm_write(47, 0x018);
    wm_write(40, 0x070);
    wm_write(41, 0x170);
    wm_write(2, 0x079);
    wm_write(3, 0x179);
    wm_write(26, 0x1F9);
    sleep_ms(100);
    wm_write(49, 0x0F7);
}

// configure i2s
static void setup_i2s(PIO pio, uint sm) {
    uint offset = pio_add_program(pio, &audio_i2s_program);
    pio_sm_config c = audio_i2s_program_get_default_config(offset);
    pio_gpio_init(pio, BCLK_PIN);
    pio_gpio_init(pio, LRCLK_PIN);
    pio_gpio_init(pio, DATA_PIN);
    sm_config_set_sideset_pins(&c, BCLK_PIN);
    sm_config_set_out_pins(&c, DATA_PIN, 1);
    sm_config_set_out_shift(&c, false, true, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    float divider = (float)clock_get_hz(clk_sys) /
                    (SAMPLE_RATE * 64.0f);
    sm_config_set_clkdiv(&c, divider);
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_consecutive_pindirs(pio, sm, BCLK_PIN, 3, true);
    pio_sm_set_pins(pio, sm, 0);
    pio_sm_exec(
        pio, sm,
        pio_encode_jmp(offset + audio_i2s_offset_entry_point)
    );
}

// Initialize ADC 
static void setup_audio_input(void) {
    adc_init();
    adc_gpio_init(AUDIO_INPUT_PIN);
    adc_select_input(AUDIO_ADC_CHANNEL);
}

// Display on core 2
static void display_core(void) {
    display_fsm_init();
    uint32_t last_display = time_us_32();
    while (true) {
        uint32_t now = time_us_32();
        if ((uint32_t)(now - last_display) >= 33333u) {
            last_display = now;
            display_fsm_tick();
        }

        sleep_ms(1);
    }
}

int main(void) {
    // Initialize components
    stdio_init_all();
    setup_audio_input();
    system_state_init();
    knob_fsm_init();
    // Run display on second core
    multicore_launch_core1(display_core);
    // Initialize I2C
    i2c_init(i2c0, 100000);
    gpio_set_function(SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(SDA_PIN);
    gpio_pull_up(SCL_PIN);
    // Initialize audio chip
    wm_init();
    // Initialize audio FSM
    audio_fsm_init();
    // Configure I2S
    PIO pio = pio1;
    uint sm = pio_claim_unused_sm(pio, true);
    setup_i2s(pio, sm);
    // start with no audio
    pio_sm_put_blocking(pio, sm, 0);
    pio_sm_put_blocking(pio, sm, 0);
    // Enable I2S
    pio_sm_set_enabled(pio, sm, true);
    // main loop
    while (true) {
        audio_fsm_tick(pio, sm);
        knob_fsm_tick();
    }
}
