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
#define SDA_PIN 4 //serial data
#define SCL_PIN 5 //serial clock
#define BCLK_PIN 10 //audio bit clock
#define LRCLK_PIN 11 //left-right channel clock
#define DATA_PIN 12 //digital audio data
#define AUDIO_INPUT_PIN 26 //audio input pin
#define AUDIO_ADC_CHANNEL 0

//write to WM8960
static bool wm_write(uint8_t reg, uint16_t val) {
    uint8_t data[2] = {(uint8_t)((reg << 1) | ((val >> 8) & 1)),(uint8_t)(val & 0xFF)};
    return i2c_write_timeout_us(i2c0, WM8960_ADDR,data, 2, false, 100000) == 2;
}

#define W(reg, val) \
    do { if (!wm_write(reg, val)) return false; } while (0)

static bool wm_init(void) {
    W(15, 0x000);
    sleep_ms(20);
    
    W(25, 0x1C0);
    sleep_ms(100);
    W(25, 0x0C0); 
    
    W(52, 0x038); 
    W(53, 0x031);
    W(54, 0x026);
    W(55, 0x0E8);
    
    W(26, 0x001); 
    sleep_ms(15);
    
    W(4, 0x005);
    W(7, 0x002);
    W(8, 0x1C0);
    
    W(5, 0x000);
    W(10, 0x0FF);
    W(11, 0x1FF);
    
    W(34, 0x100);
    W(37, 0x100);
    W(47, 0x018);
    
    W(40, 0x070);
    W(41, 0x170);
    
    W(2, 0x079);
    W(3, 0x179);
    
    W(26, 0x1F9);
    sleep_ms(100);
    W(49, 0x0F7);
    
    return true;
}

#undef W

//configure pico for i2s
static void setup_i2s(PIO pio, uint sm) {
    uint offset = pio_add_program(pio, &audio_i2s_program);
    pio_sm_config c = audio_i2s_program_get_default_config(offset);
    
    pio_gpio_init(pio, BCLK_PIN);
    pio_gpio_init(pio, LRCLK_PIN);
    pio_gpio_init(pio, DATA_PIN);
    
    sm_config_set_sideset_pins(&c, BCLK_PIN);
    sm_config_set_out_pins(&c, DATA_PIN, 1); //GPIO12 as audio output
    sm_config_set_out_shift(&c, false, true, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);

    float divider =(float)clock_get_hz(clk_sys) /(SAMPLE_RATE * 64.0f); //clock divider for audio processing
    sm_config_set_clkdiv(&c, divider);
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_consecutive_pindirs(pio, sm, BCLK_PIN, 3, true);
    pio_sm_set_pins(pio, sm, 0); //initial output = 0
    pio_sm_exec(pio, sm,pio_encode_jmp(offset + audio_i2s_offset_entry_point)
    );
}

//initialize ADC for audio inupt
static void setup_audio_input(void) {
    adc_init();
    adc_gpio_init(AUDIO_INPUT_PIN);
    adc_select_input(AUDIO_ADC_CHANNEL);
}

//Initialize display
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
    //initialize all 
    stdio_init_all();
    setup_audio_input();
    system_state_init();
    knob_fsm_init();
    
    multicore_launch_core1(display_core);
    i2c_init(i2c0, 100000);
    gpio_set_function(SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(SDA_PIN);
    gpio_pull_up(SCL_PIN);

    while (!wm_init()) {
        sleep_ms(2000);
    }

    //initailze audio fsm
    audio_fsm_init();
    
    PIO pio = pio1;
    uint sm = pio_claim_unused_sm(pio, true);
    setup_i2s(pio, sm);

    pio_sm_put_blocking(pio, sm, 0); //start with silent audio
    pio_sm_put_blocking(pio, sm, 0);
    pio_sm_set_enabled(pio, sm, true); //enable I2S
    
    while (true) {
        audio_fsm_tick(pio, sm); //tick audio_fsm
        knob_fsm_tick(); //tick knob_fsm
    }
}
