# Regression tests

Checks for bugs that were fixed in this copy of the SDK, so they do not come back unnoticed.
Load the SDK into the terminal first, then run these from this folder.

| Command | What it checks | Needs |
|---|---|---|
| `python run.py` | Builds the test program, flashes it, and prints PASS or FAIL for each check | Board on USB |
| `python options.py` | Menuconfig options that used to break the build | Nothing |
| `python host_mdns.py` | The mDNS name parser with damaged packets | gcc |

Each command ends with exit code 0 when everything passes.

## Board tests

- Nothing has to be wired to the board. The tests use GPIO2, 4, 5, 14 and 15 (D4, D2, D1, D5 and D8 on
  a NodeMCU), so disconnect anything that is attached to those pins.
- The test program replaces the program on the board.
- Use `-p` for a port other than `/dev/ttyUSB0`.
- `--only GROUP ...` runs some groups only: `timers pins spi i2c system cxx net tls wifi`.
- `spi` tests the SPI slave and needs four wires on the board: D1-D5, D4-D7, D0-D6 and D2-D8. Without them it is
  skipped. Unplug the board before you connect them, and remove them afterwards.
- `i2c` needs a PCF8574, for example on an I2C board for character LCDs: SDA to D2, SCL to D1, VCC to 3V and GND to G.
  Without it, it is skipped.
- The I2C checks need the resistor that pulls GPIO15 down, which every NodeMCU has.
- Test with other options like this:
  `python run.py --build-dir build_tls13 --config CONFIG_MBEDTLS_V3=y CONFIG_MBEDTLS_SSL_PROTO_TLS1_3=y`

### Wi-Fi

The Wi-Fi and internet HTTPS checks are skipped unless a 2.4 GHz network is given. Put it in a file
outside the SDK:

    SSID=name
    PASS=password

and run `python run.py --wifi FILE`. The name and password are sent over USB when the test runs. They are
not compiled into the program or stored in flash.

If you remove the password of that access point but keep PASS in the file, the same command checks instead that a
station with a password does not join an open network with the name it knows.

The HTTPS server must have an RSA certificate that leads to ISRG Root X1, and must wait at least 10 seconds for
the handshake. letsencrypt.org, for example, hangs up after about 4 seconds, which is too short for this chip.

## Adding a test

Add a `CHECK(condition, "what is checked")` to the matching `main/test_*.c` file. Make sure that it fails
without the fix.

The keys in `main/certs` were made for these tests and protect nothing.

## Not covered

- I2C with a real device
- SPI slave mode (needs a second board)
- Whether joining an open network with the same name is refused (needs a second access point)
- The one byte overflow in the WebSocket client handshake (the test runs that code, but cannot see the overflow)
