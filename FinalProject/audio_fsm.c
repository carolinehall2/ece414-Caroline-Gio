#include "audio_fsm.h"
#include <stdint.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "knob_fsm.h"

#define AUDIO_ADC_CHANNEL 0
#define AUDIO_GAIN 32

static int32_t dc_bias;
static int32_t bass_low;
static int32_t upper_low;
static int32_t mid_smooth;
static int32_t treble_smooth;

void audio_fsm_init(void) {
    adc_select_input(AUDIO_ADC_CHANNEL);
    sleep_ms(100);
    uint32_t bias_sum = 0;
    for (int i = 0; i < 256; i++) { // measure bias voltage
        bias_sum += adc_read();
        sleep_us(20);
    }
    dc_bias = (int32_t)(bias_sum / 256u) * 1024; 
    bass_low = 0;
    upper_low = 0;
    mid_smooth = 2048 * 256; // start smoothing at midpoint
    treble_smooth = 2048 * 256;
}

void audio_fsm_tick(PIO pio, uint sm) {
    uint16_t raw = adc_read();  // Read sample
    dc_bias += ((int32_t)raw * 1024 - dc_bias) / 1024; // update DC bias
    int32_t centered = (int32_t)raw - (dc_bias / 1024); // subtract bias to center audio
    bass_low += ((centered * 256) - bass_low) / 22; // low frequency low pass
    int32_t low = bass_low / 256;
    upper_low += ((centered * 256) - upper_low) / 4; // high frequency low pass
    int32_t upper = upper_low / 256;
    int32_t mid_band = upper - low; // isolate midrange
    int32_t treble_band = centered - upper; //isolate treble 
    mid_smooth += (((int32_t)mid_val * 256) - mid_smooth) / 64; //smooth midrange 
    treble_smooth += (((int32_t)treble_val * 256) - treble_smooth) / 64; //smooth treble 
    int32_t mid_adjust = (mid_smooth / 256) - 2048; // make middle of pot neutral
    int32_t treble_adjust = (treble_smooth / 256) - 2048;
    int32_t bass_adjust = (int32_t)bass_val - 2048;
    int32_t bass_processed;
    if (bass_adjust >= 0) { //apply bass
        bass_processed = centered + (low * bass_adjust * 3) / 2048;
    } else {
        bass_processed = centered + (low * bass_adjust) / 2048;
    }
    int32_t eq_processed = bass_processed; //start with bass
    eq_processed += (mid_band * mid_adjust) / 2048; //apply midrange
    eq_processed += (treble_band * treble_adjust) / 2048; //apply treble 
    int32_t amplified = eq_processed * AUDIO_GAIN; //amplify audio 
    amplified = (int32_t)(((int64_t)amplified * volume_val) / 4095); //apply volume
    if (amplified > 32767) { // limit output to signed 16-bits
        amplified = 32767;
    }
    if (amplified < -32768) {
        amplified = -32768;
    }
    int16_t sample = (int16_t)amplified; // convert to 16 bits
    uint16_t audio16 = (uint16_t)sample;
    uint32_t stereo = ((uint32_t)audio16 << 16) | (uint32_t)audio16;
    pio_sm_put_blocking(pio, sm, stereo); //send through i2s
}
