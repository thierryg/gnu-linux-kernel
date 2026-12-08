# 52-iio: IIO accelerometer with a triggered buffer

- `viio.c`: `devm_iio_device_alloc()` + `iio_chan_spec` table (3 modified
  accel channels, a temperature channel with raw/offset/scale, the soft
  timestamp), `->read_raw()`, `->read_avail()` (sampling_frequency list),
  `->write_raw()`, direct/buffer exclusion with `iio_device_claim_direct()`,
  `devm_iio_triggered_buffer_setup()` with `iio_pollfunc_store_time` and a
  threaded handler pushing scans with `iio_push_to_buffers_with_ts()`,
  buffer setup ops driving runtime PM.
- The test creates an hrtimer software trigger through configfs
  (`/sys/kernel/config/iio/triggers/hrtimer/NAME`), enables scan elements and
  reads `/dev/iio:deviceN` with `user/iio_read.c`, which rebuilds the scan
  layout from `scan_elements/*_{en,index,type}`.
- Real hardware: an i2c/spi driver with regmap; expose the chip's data-ready
  interrupt as a device trigger (`devm_iio_trigger_alloc()`,
  `iio_trigger_poll()` in the IRQ handler) and prefer a FIFO + `hwfifo_*`
  attributes when the chip has one.
