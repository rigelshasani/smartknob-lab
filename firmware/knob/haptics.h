// Haptic engine: SimpleFOC torque control producing virtual detents and end stops.
// Adapted from upstream motor_task.h (itself from Scott Bezek's SmartKnob), with:
//  - consistent rotation inversion (upstream's SK_INVERT_ROTATION path was half-applied)
//  - an optional "tick" torque pulse on every detent for a crisper click
//  - no serial debug output (the USB serial port carries the host protocol)
#pragma once
#include <SimpleFOC.h>
#include <SPI.h>
#include "config.h"

struct KnobConfig {
  int32_t num_positions;        // 0 = unbounded, 1 = return-to-centre spring, N = positions 0..N-1
  int32_t position;             // current/starting position
  float position_width_radians; // detent spacing
  float detent_strength_unit;   // pull toward the detent centre (0 = smooth)
  float endstop_strength_unit;  // stiffness of the end stops
  float snap_point;             // fraction of a detent to cross before snapping (>1 normal, ~0.55 switch)
  float tick_strength;          // extra torque pulse on each detent change (0 = off, ~1-4 typical)
};

struct KnobState {
  int32_t current_position;
  float sub_position_unit;      // -0.5..0.5 within the current detent
  KnobConfig config;
};

enum class HapticCommandType : uint8_t { CONFIG, PULSE };

struct HapticCommand {
  HapticCommandType type;
  KnobConfig config; // CONFIG
  float strength;    // PULSE
};

static QueueHandle_t haptic_cmd_queue;
static QueueHandle_t knob_state_queue;
static volatile bool haptics_enabled = true;

static SPIClass *encoder_spi = nullptr;

static float read_mt6701() {
  encoder_spi->beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_MT6701_CS, LOW);
  uint16_t raw = encoder_spi->transfer16(0);
  digitalWrite(PIN_MT6701_CS, HIGH);
  encoder_spi->endTransaction();
  return (float)(raw >> 2) * _2PI / 16384.0f; // 14-bit angle
}

static void init_mt6701() {
  encoder_spi = new SPIClass(HSPI);
  encoder_spi->begin(PIN_MT6701_SCK, PIN_MT6701_MISO, -1, PIN_MT6701_CS);
  pinMode(PIN_MT6701_CS, OUTPUT);
  digitalWrite(PIN_MT6701_CS, HIGH);
}

static BLDCMotor motor = BLDCMotor(MOTOR_POLE_PAIRS);
static BLDCDriver3PWM driver = BLDCDriver3PWM(PIN_MOTOR_A, PIN_MOTOR_B, PIN_MOTOR_C);
static GenericSensor encoder = GenericSensor(read_mt6701, init_mt6701);

static const float DEAD_ZONE_DETENT_PERCENT = 0.2f;
static const float DEAD_ZONE_RAD = 1 * _PI / 180;
static const float IDLE_VELOCITY_EWMA_ALPHA = 0.001f;
static const float IDLE_VELOCITY_RAD_PER_SEC = 0.05f;
static const uint32_t IDLE_CORRECTION_DELAY_MILLIS = 500;
static const float IDLE_CORRECTION_MAX_ANGLE_RAD = 5 * PI / 180;
static const float IDLE_CORRECTION_RATE_ALPHA = 0.0005f;

static inline float shaft_angle() {
#if KNOB_INVERT_ROTATION
  return -motor.shaft_angle;
#else
  return motor.shaft_angle;
#endif
}

static inline void apply_torque(float t) {
#if KNOB_INVERT_ROTATION
  motor.move(-t);
#else
  motor.move(t);
#endif
}

// Fine detents need more D (artificial "clickiness"); coarse ones less, to avoid noise.
static void update_derivative(const KnobConfig &c) {
  const float lower = c.detent_strength_unit * 0.08f;
  const float upper = c.detent_strength_unit * 0.02f;
  const float w_lo = radians(3), w_hi = radians(8);
  float raw = lower + (upper - lower) / (w_hi - w_lo) * (c.position_width_radians - w_lo);
  motor.PID_velocity.D = constrain(raw, min(lower, upper), max(lower, upper));
}

// A short symmetric torque burst: felt as a crisp click. Blocks for ~2*n FOC iterations.
static void torque_pulse(float strength, uint8_t n = 3) {
  apply_torque(strength);
  for (uint8_t i = 0; i < n; i++) { motor.loopFOC(); delayMicroseconds(1000); }
  apply_torque(-strength);
  for (uint8_t i = 0; i < n; i++) { motor.loopFOC(); delayMicroseconds(1000); }
  apply_torque(0);
  motor.loopFOC();
}

static void haptics_task(void *) {
  encoder.init();
  motor.linkSensor(&encoder);
  driver.pwm_frequency = 50000;
  driver.voltage_power_supply = 5;
  driver.init();
  motor.linkDriver(&driver);
  motor.foc_modulation = FOCModulationType::SpaceVectorPWM;
  motor.controller = MotionControlType::torque;
  motor.PID_velocity.P = 2;
  motor.PID_velocity.I = 0;
  motor.PID_velocity.D = 0.08;
  motor.PID_velocity.output_ramp = 10000;
  motor.PID_velocity.limit = 10;
  motor.voltage_limit = 5;
  motor.LPF_velocity.Tf = 0.01;
  motor.velocity_limit = 40;
  motor.init();
  motor.initFOC(); // calibrates direction + electrical zero (the knob twitches at boot)

  KnobConfig config = {0, 0, radians(10), 0, 1, 1.1f, 0};
  float detent_center = shaft_angle();
  float idle_ewma = 0;
  uint32_t idle_start = 0, last_publish = 0;

  for (;;) {
    if (!haptics_enabled) { vTaskDelay(10); continue; }

    HapticCommand cmd;
    if (xQueueReceive(haptic_cmd_queue, &cmd, 0) == pdTRUE) {
      if (cmd.type == HapticCommandType::CONFIG) {
        config = cmd.config;
        detent_center = shaft_angle();
        update_derivative(config);
      } else {
        torque_pulse(cmd.strength);
      }
    }

    encoder.update();
    idle_ewma = motor.shaft_velocity * IDLE_VELOCITY_EWMA_ALPHA + idle_ewma * (1 - IDLE_VELOCITY_EWMA_ALPHA);
    if (fabsf(idle_ewma) > IDLE_VELOCITY_RAD_PER_SEC) {
      idle_start = 0;
    } else if (idle_start == 0) {
      idle_start = millis();
    }

    // At rest near (but not on) a detent: slowly move the detent to where the knob sits,
    // so it doesn't hum trying to hold a fraction of a degree.
    if (idle_start > 0 && millis() - idle_start > IDLE_CORRECTION_DELAY_MILLIS &&
        fabsf(shaft_angle() - detent_center) < IDLE_CORRECTION_MAX_ANGLE_RAD) {
      detent_center = shaft_angle() * IDLE_CORRECTION_RATE_ALPHA + detent_center * (1 - IDLE_CORRECTION_RATE_ALPHA);
    }

    float to_center = shaft_angle() - detent_center;
    int8_t moved = 0;
    if (to_center > config.position_width_radians * config.snap_point &&
        (config.num_positions <= 0 || config.position < config.num_positions - 1)) {
      detent_center += config.position_width_radians;
      to_center -= config.position_width_radians;
      config.position++;
      moved = 1;
    } else if (to_center < -config.position_width_radians * config.snap_point &&
               (config.num_positions <= 0 || config.position > 0)) {
      detent_center -= config.position_width_radians;
      to_center += config.position_width_radians;
      config.position--;
      moved = -1;
    }

    float dead_zone = constrain(to_center,
                                fmaxf(-config.position_width_radians * DEAD_ZONE_DETENT_PERCENT, -DEAD_ZONE_RAD),
                                fminf(config.position_width_radians * DEAD_ZONE_DETENT_PERCENT, DEAD_ZONE_RAD));
    bool out_of_bounds = config.num_positions > 0 &&
                         ((to_center < 0 && config.position == 0) ||
                          (to_center > 0 && config.position == config.num_positions - 1));
    motor.PID_velocity.limit = 10;
    motor.PID_velocity.P = out_of_bounds ? config.endstop_strength_unit * 4 : config.detent_strength_unit * 4;

    if (fabsf(motor.shaft_velocity) > 60) {
      apply_torque(0); // runaway protection
    } else {
      apply_torque(motor.PID_velocity(-to_center + dead_zone));
    }
    if (moved && config.tick_strength > 0) torque_pulse(config.tick_strength * moved, 2);

    if (millis() - last_publish > 10 || moved) {
      KnobState s = {config.position, -to_center / config.position_width_radians, config};
      xQueueOverwrite(knob_state_queue, &s);
      last_publish = millis();
    }
    motor.loopFOC();
    vTaskDelay(1);
  }
}

static void haptics_begin() {
  haptic_cmd_queue = xQueueCreate(5, sizeof(HapticCommand));
  knob_state_queue = xQueueCreate(1, sizeof(KnobState));
  // Priority 2: the FOC loop outranks the Arduino loop() (priority 1) on the same core.
  xTaskCreatePinnedToCore(haptics_task, "haptics", 8192, nullptr, 2, nullptr, 1);
}

static void haptics_set_config(const KnobConfig &c) {
  HapticCommand cmd = {HapticCommandType::CONFIG, c, 0};
  xQueueSend(haptic_cmd_queue, &cmd, portMAX_DELAY);
}

static void haptics_pulse(float strength) {
  HapticCommand cmd = {HapticCommandType::PULSE, {}, strength};
  xQueueSend(haptic_cmd_queue, &cmd, 0);
}
