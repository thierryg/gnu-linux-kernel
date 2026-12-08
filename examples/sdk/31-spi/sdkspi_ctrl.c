// SPDX-License-Identifier: GPL-2.0
/*
 * sdkspi_ctrl.c - SDK template: an SPI controller (host) driver.
 *
 * An SPI controller driver moves bits; the SPI core (drivers/spi/spi.c) does
 * everything else: the message queue and its kthread, chip-select sequencing,
 * DMA mapping helpers, statistics, spidev, device instantiation from DT/ACPI.
 * The driver allocates a struct spi_controller (devm_spi_alloc_host()), says
 * what it supports (modes, word sizes, speed, number of chip selects), and
 * provides:
 *   - set_cs(spi, level): drive the chip-select line;
 *   - transfer_one(ctlr, spi, xfer): shift xfer->len bytes out of tx_buf and
 *     into rx_buf; return 0 when done (synchronous), or 1 and call
 *     spi_finalize_current_transfer() later (interrupt/DMA driven).
 *
 * Behind this controller, each chip select has an emulated "register chip"
 * (128 8-bit registers, WHO_AM_I at 0x0f = 0x6b) with the usual protocol:
 * first byte = R/W bit (0x80 = read) | 7-bit address, then data bytes with
 * auto-increment; the transaction ends when CS is released. A real driver
 * replaces sdkspi_chip_xfer() by register accesses to its SPI block.
 *
 * Board description: the module creates the platform device "sdkspi_ctrl"
 * and, once the controller is registered, two SPI devices (what DT child
 * nodes or spi_register_board_info() would declare):
 *   CS0: "sdkspi_dev" (bound to the sdkspi_dev client driver)
 *   CS1: "sdkspi_raw" (no driver: bind it to spidev with driver_override)
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/spi/spi.h>

#define SDKSPI_NCS		2
#define SDKSPI_NREGS		128
#define SDKSPI_WHO_AM_I		0x0f

struct sdkspi_chip {
	u8 regs[SDKSPI_NREGS];
	bool cmd_phase;		/* next byte is the command byte */
	bool read;
	u8 addr;
};

struct sdkspi {
	/* chip[] is only touched from the SPI message pump: no lock needed. */
	struct sdkspi_chip chip[SDKSPI_NCS];
	struct spi_device *dev[SDKSPI_NCS];
};

static struct platform_device *sdkspi_pdev;

/* The emulated chip: one byte in, one byte out (full duplex). */
static u8 sdkspi_chip_xfer(struct sdkspi_chip *c, u8 in)
{
	u8 out = 0xff;

	if (c->cmd_phase) {
		c->cmd_phase = false;
		c->read = in & 0x80;
		c->addr = in & 0x7f;
		return out;
	}
	if (c->read)
		out = c->regs[c->addr];
	else if (c->addr != SDKSPI_WHO_AM_I)	/* read-only register */
		c->regs[c->addr] = in;
	c->addr = (c->addr + 1) % SDKSPI_NREGS;
	return out;
}

/*
 * set_cs(): 'level' is the electrical level to drive. The core already
 * inverted it for active-low chip selects (the default): asserted = !level
 * unless the device has SPI_CS_HIGH. Called from the message pump (process
 * context) around each message (and between transfers with cs_change).
 */
static void sdkspi_set_cs(struct spi_device *spi, bool level)
{
	struct sdkspi *s = spi_controller_get_devdata(spi->controller);
	bool asserted = (spi->mode & SPI_CS_HIGH) ? level : !level;

	if (asserted)
		s->chip[spi_get_chipselect(spi, 0)].cmd_phase = true;
}

/*
 * transfer_one(): process context (the controller's kthread, or the caller
 * for spi_sync() with the "sync" fast path). tx_buf or rx_buf may be NULL:
 * send zeros / discard. Return 0: transfer complete.
 */
static int sdkspi_transfer_one(struct spi_controller *ctlr,
			       struct spi_device *spi, struct spi_transfer *xfer)
{
	struct sdkspi *s = spi_controller_get_devdata(ctlr);
	struct sdkspi_chip *c = &s->chip[spi_get_chipselect(spi, 0)];
	const u8 *tx = xfer->tx_buf;
	u8 *rx = xfer->rx_buf;
	unsigned int i;
	u8 out;

	for (i = 0; i < xfer->len; i++) {
		out = sdkspi_chip_xfer(c, tx ? tx[i] : 0);
		if (rx)
			rx[i] = out;
	}
	return 0;
}

/* setup(): a device was added or changed its mode/speed; validate it. */
static int sdkspi_setup(struct spi_device *spi)
{
	if (spi->max_speed_hz > spi->controller->max_speed_hz)
		spi->max_speed_hz = spi->controller->max_speed_hz;
	return 0;
}

static struct spi_board_info sdkspi_board[SDKSPI_NCS] = {
	{ .modalias = "sdkspi_dev", .max_speed_hz = 10000000, .chip_select = 0,
	  .mode = SPI_MODE_0 },
	{ .modalias = "sdkspi_raw", .max_speed_hz = 1000000, .chip_select = 1,
	  .mode = SPI_MODE_0 },
};

static void sdkspi_remove_devices(void *data)
{
	struct sdkspi *s = data;
	int i;

	for (i = 0; i < SDKSPI_NCS; i++)
		if (s->dev[i])
			spi_unregister_device(s->dev[i]);
}

static int sdkspi_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct spi_controller *ctlr;
	struct sdkspi *s;
	int i, ret;

	/* Controller + private data in one allocation, freed by devm. */
	ctlr = devm_spi_alloc_host(dev, sizeof(*s));
	if (!ctlr)
		return -ENOMEM;
	s = spi_controller_get_devdata(ctlr);
	for (i = 0; i < SDKSPI_NCS; i++)
		s->chip[i].regs[SDKSPI_WHO_AM_I] = 0x6b;

	ctlr->bus_num = -1;			/* dynamic: spiN */
	ctlr->num_chipselect = SDKSPI_NCS;
	ctlr->mode_bits = SPI_CPOL | SPI_CPHA | SPI_CS_HIGH | SPI_LSB_FIRST;
	ctlr->bits_per_word_mask = SPI_BPW_MASK(8);
	ctlr->min_speed_hz = 1000;
	ctlr->max_speed_hz = 50000000;
	ctlr->setup = sdkspi_setup;
	ctlr->set_cs = sdkspi_set_cs;
	ctlr->transfer_one = sdkspi_transfer_one;
	ctlr->dev.of_node = dev->of_node;	/* DT children become devices */

	ret = devm_spi_register_controller(dev, ctlr);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register controller\n");

	/* Board code: declare the chips (DT would list them as children). */
	ret = devm_add_action(dev, sdkspi_remove_devices, s);
	if (ret)
		return ret;
	for (i = 0; i < SDKSPI_NCS; i++) {
		s->dev[i] = spi_new_device(ctlr, &sdkspi_board[i]);
		if (!s->dev[i])
			return dev_err_probe(dev, -ENODEV, "cannot add CS%d\n", i);
	}
	dev_info(dev, "%s: %d chip selects, %u Hz max\n", dev_name(&ctlr->dev),
		 SDKSPI_NCS, ctlr->max_speed_hz);
	return 0;
}

static struct platform_driver sdkspi_driver = {
	.probe = sdkspi_probe,
	.driver = { .name = "sdkspi_ctrl" },
};

static int __init sdkspi_init(void)
{
	int ret = platform_driver_register(&sdkspi_driver);

	if (ret)
		return ret;
	sdkspi_pdev = platform_device_register_simple("sdkspi_ctrl", -1, NULL, 0);
	if (IS_ERR(sdkspi_pdev)) {
		platform_driver_unregister(&sdkspi_driver);
		return PTR_ERR(sdkspi_pdev);
	}
	return 0;
}

static void __exit sdkspi_exit(void)
{
	platform_device_unregister(sdkspi_pdev);
	platform_driver_unregister(&sdkspi_driver);
}

module_init(sdkspi_init);
module_exit(sdkspi_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: SPI controller driver with emulated register chips");
MODULE_LICENSE("GPL");
