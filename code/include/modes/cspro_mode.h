#ifndef CSPRO_MODE_H
#define CSPRO_MODE_H

// EXPERIMENTAL: pretend to be a MOZA CS Pro (W17) on the quick-release I2C bus.
//
// The base-to-wheel link for CS Pro class wheels is not documented. This mode
// answers as an I2C slave (default address 0x20, which the base probes on the
// ES bus without getting an answer), feeds everything the base writes into a
// MOZA frame parser, queues CS Pro replies for the base to read, and logs all
// bus traffic to USB serial. Buttons are not reported: their format is unknown.
//
// USB serial commands (any baud, newline-terminated):
//   a <hex>   change I2C slave address        i <hex>  idle byte for empty reads
//   r 0|1     responder off (log only) / on   s        print status
//   h         help

namespace cspro {

void setup();
void loop();

}  // namespace cspro

#endif
