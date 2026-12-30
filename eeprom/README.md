# Default board memory

The boards' default settings, under MAME's set names. The program reads them as `nvram.bin` and `security.bin` in the game's
data folder, so an installer copies them there under those names. The game's own settings and scores go to `nvram.sav` beside them.

| File | Chip | Bytes |
|---|---|---|
| `<game>.eeprom` | M48T58 battery-backed RAM: settings, scores and counters | 8192, the clock's last 8 zero |
| `nbapbp-security.eeprom` | X76F041 security EEPROM: the region | 548 |

They were read from the port's saves after a first start. Those begin with the images of MAME 0.289's sets, and still are nearly
the same: Gradius IV differs in 2 bytes, Teraburst in 4, the others in none, the clock apart.
