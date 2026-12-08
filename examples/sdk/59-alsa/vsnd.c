// SPDX-License-Identifier: GPL-2.0
/*
 * vsnd.c - SDK template: a minimal ALSA sound card.
 *
 * One card, one PCM device with one playback and one capture substream,
 * one mixer control. The "hardware" is a pair of virtual DMA engines
 * clocked by a high-resolution timer: every period the timer
 *   - playback: consumes one period from the ring buffer (it computes the
 *     peak level, as a codec would turn samples into sound);
 *   - capture:  writes one period of a sawtooth into the ring buffer, its
 *     amplitude set by the "Capture Volume" control;
 * then advances the hardware pointer and calls snd_pcm_period_elapsed(),
 * exactly what the interrupt handler of a real DMA controller does.
 *
 * ABI: /dev/snd/controlC<n>, /dev/snd/pcmC<n>D0p, /dev/snd/pcmC<n>D0c,
 * /proc/asound/card<n>/vsnd (statistics, read-only).
 *
 * Real hardware: replace the hrtimer by the DMA "period" interrupt, keep
 * the buffer in DMA memory (SNDRV_DMA_TYPE_DEV instead of _VMALLOC) and
 * read the DMA position register in .pointer. For SoC audio (I2S + codec)
 * use ASoC instead: snd_soc_component_driver + snd_soc_dai_driver.
 */
#include <linux/hrtimer.h>
#include <linux/math64.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <sound/control.h>
#include <sound/core.h>
#include <sound/info.h>
#include <sound/initval.h>
#include <sound/pcm.h>

#define VSND_DRIVER	"vsnd"
#define VSND_SAW_FRAMES	256	/* sawtooth period in frames */

static int index = SNDRV_DEFAULT_IDX1;	/* card slot, -1 = first free */
static char *id = SNDRV_DEFAULT_STR1;	/* card id string */
module_param(index, int, 0444);
MODULE_PARM_DESC(index, "Index value for the vsnd card.");
module_param(id, charp, 0444);
MODULE_PARM_DESC(id, "ID string for the vsnd card.");

/* Per-substream state: the virtual DMA engine of one direction. */
struct vsnd_stream {
	struct snd_pcm_substream *substream;
	struct hrtimer timer;		/* the period "interrupt"            */
	ktime_t period_time;		/* period duration                   */
	spinlock_t lock;		/* protects the fields below         */
	snd_pcm_uframes_t hw_ptr;	/* position in the ring, in frames   */
	bool running;
	unsigned int phase;		/* capture: sawtooth phase           */
	u16 peak;			/* playback: peak of last period     */
};

/* Per-card state. */
struct vsnd {
	struct snd_card *card;
	struct snd_pcm *pcm;
	spinlock_t mixer_lock;		/* protects volume                    */
	int volume;			/* "Capture Volume", 0..100 percent   */
	atomic64_t frames[2];		/* frames moved, per direction        */
	atomic_t periods[2];		/* period interrupts, per direction   */
	u16 last_peak;			/* playback peak, for /proc           */
};

/*
 * What the hardware can do. ALSA's hw_params refinement intersects this
 * with the user's request; constraints added in .open narrow it further.
 */
static const struct snd_pcm_hardware vsnd_pcm_hw = {
	.info			= SNDRV_PCM_INFO_MMAP |
				  SNDRV_PCM_INFO_MMAP_VALID |
				  SNDRV_PCM_INFO_INTERLEAVED |
				  SNDRV_PCM_INFO_BLOCK_TRANSFER |
				  /* .pointer moves by whole periods: */
				  SNDRV_PCM_INFO_BATCH,
	.formats		= SNDRV_PCM_FMTBIT_S16_LE,
	.rates			= SNDRV_PCM_RATE_8000_48000,
	.rate_min		= 8000,
	.rate_max		= 48000,
	.channels_min		= 1,
	.channels_max		= 2,
	.buffer_bytes_max	= 128 * 1024,
	.period_bytes_min	= 256,
	.period_bytes_max	= 32 * 1024,
	.periods_min		= 2,
	.periods_max		= 32,
};

/* ------------------------------------------------------------------ */
/* The virtual DMA engine                                              */
/* ------------------------------------------------------------------ */

/* Capture: fill @frames frames at the hardware pointer with a sawtooth. */
static void vsnd_capture_fill(struct vsnd *vs, struct vsnd_stream *st,
			      struct snd_pcm_runtime *rt,
			      snd_pcm_uframes_t frames)
{
	int vol = READ_ONCE(vs->volume);
	snd_pcm_uframes_t i;
	unsigned int ch;

	for (i = 0; i < frames; i++) {
		snd_pcm_uframes_t pos = (st->hw_ptr + i) % rt->buffer_size;
		s16 *frame = (s16 *)(rt->dma_area + frames_to_bytes(rt, pos));
		/* -32768..32767 ramp, scaled by the volume control */
		s32 v = ((s32)(st->phase * 65536 / VSND_SAW_FRAMES) - 32768);

		v = v * vol / 100;
		for (ch = 0; ch < rt->channels; ch++)
			frame[ch] = cpu_to_le16((s16)v);
		st->phase = (st->phase + 1) % VSND_SAW_FRAMES;
	}
}

/* Playback: "play" @frames frames: compute their peak absolute value. */
static void vsnd_playback_consume(struct vsnd_stream *st,
				  struct snd_pcm_runtime *rt,
				  snd_pcm_uframes_t frames)
{
	snd_pcm_uframes_t i;
	unsigned int ch;
	u16 peak = 0;

	for (i = 0; i < frames; i++) {
		snd_pcm_uframes_t pos = (st->hw_ptr + i) % rt->buffer_size;
		s16 *frame = (s16 *)(rt->dma_area + frames_to_bytes(rt, pos));

		for (ch = 0; ch < rt->channels; ch++) {
			s16 s = (s16)le16_to_cpu(frame[ch]);
			u16 a = s < 0 ? -(s32)s : s;

			peak = max(peak, a);
		}
	}
	st->peak = peak;
}

/*
 * The period interrupt. HRTIMER_MODE_REL_SOFT: runs in softirq context,
 * like snd-dummy; snd_pcm_period_elapsed() takes the stream lock itself
 * and may call .trigger(STOP) on xrun, so call it without our lock held.
 */
static enum hrtimer_restart vsnd_timer_fn(struct hrtimer *t)
{
	struct vsnd_stream *st = container_of(t, struct vsnd_stream, timer);
	struct snd_pcm_substream *ss = st->substream;
	struct snd_pcm_runtime *rt = ss->runtime;
	struct vsnd *vs = snd_pcm_substream_chip(ss);
	int dir = ss->stream;

	spin_lock(&st->lock);
	if (!st->running) {
		spin_unlock(&st->lock);
		return HRTIMER_NORESTART;
	}
	if (dir == SNDRV_PCM_STREAM_CAPTURE) {
		vsnd_capture_fill(vs, st, rt, rt->period_size);
	} else {
		vsnd_playback_consume(st, rt, rt->period_size);
		vs->last_peak = st->peak;
	}
	st->hw_ptr = (st->hw_ptr + rt->period_size) % rt->buffer_size;
	spin_unlock(&st->lock);

	atomic64_add(rt->period_size, &vs->frames[dir]);
	atomic_inc(&vs->periods[dir]);
	snd_pcm_period_elapsed(ss);

	hrtimer_forward_now(t, st->period_time);
	return HRTIMER_RESTART;
}

/* ------------------------------------------------------------------ */
/* snd_pcm_ops                                                         */
/* ------------------------------------------------------------------ */

/* open: a process opened the PCM. Allocate per-stream state, set hw. */
static int vsnd_pcm_open(struct snd_pcm_substream *ss)
{
	struct snd_pcm_runtime *rt = ss->runtime;
	struct vsnd_stream *st;
	int ret;

	st = kzalloc(sizeof(*st), GFP_KERNEL);
	if (!st)
		return -ENOMEM;
	st->substream = ss;
	spin_lock_init(&st->lock);
	hrtimer_setup(&st->timer, vsnd_timer_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL_SOFT);
	rt->private_data = st;
	rt->hw = vsnd_pcm_hw;

	/* Our "DMA" moves whole periods: the buffer must hold N periods. */
	ret = snd_pcm_hw_constraint_integer(rt, SNDRV_PCM_HW_PARAM_PERIODS);
	if (ret < 0) {
		kfree(st);
		return ret;
	}
	return 0;
}

/* close: last user gone. The stream is stopped (sync_stop already ran). */
static int vsnd_pcm_close(struct snd_pcm_substream *ss)
{
	struct vsnd_stream *st = ss->runtime->private_data;

	hrtimer_cancel(&st->timer);
	kfree(st);
	return 0;
}

/*
 * hw_params: format/rate/channels/buffer are chosen. With managed buffers
 * the core has already allocated rt->dma_area: nothing to do here but a
 * real driver programs its clock tree (PLL, dividers) now. hw_free is
 * optional for the same reason.
 */
static int vsnd_pcm_hw_params(struct snd_pcm_substream *ss,
			      struct snd_pcm_hw_params *params)
{
	dev_dbg(ss->pcm->card->dev, "%s: %u Hz, %u ch, period %u frames\n",
		ss->stream ? "capture" : "playback", params_rate(params),
		params_channels(params), params_period_size(params));
	return 0;
}

/*
 * prepare: called before start and after an xrun; may be called several
 * times. Reset the DMA position and compute the period duration.
 */
static int vsnd_pcm_prepare(struct snd_pcm_substream *ss)
{
	struct snd_pcm_runtime *rt = ss->runtime;
	struct vsnd_stream *st = rt->private_data;
	u64 ns = div_u64((u64)rt->period_size * NSEC_PER_SEC, rt->rate);

	spin_lock_irq(&st->lock);
	st->hw_ptr = 0;
	st->phase = 0;
	st->period_time = ns_to_ktime(ns);
	spin_unlock_irq(&st->lock);
	return 0;
}

/*
 * trigger: start/stop the DMA. Called in ATOMIC context with the stream
 * lock held (unless pcm->nonatomic): never sleep here, which is why the
 * timer is only flagged on STOP and cancelled in .sync_stop.
 */
static int vsnd_pcm_trigger(struct snd_pcm_substream *ss, int cmd)
{
	struct vsnd_stream *st = ss->runtime->private_data;

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
		spin_lock(&st->lock);
		st->running = true;
		spin_unlock(&st->lock);
		hrtimer_start(&st->timer, st->period_time,
			      HRTIMER_MODE_REL_SOFT);
		return 0;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		spin_lock(&st->lock);
		st->running = false;
		spin_unlock(&st->lock);
		return 0;
	}
	return -EINVAL;
}

/* sync_stop: non-atomic; wait until the "interrupt" can no longer run. */
static int vsnd_pcm_sync_stop(struct snd_pcm_substream *ss)
{
	struct vsnd_stream *st = ss->runtime->private_data;

	hrtimer_cancel(&st->timer);
	return 0;
}

/* pointer: current hardware position in the ring buffer, in frames. */
static snd_pcm_uframes_t vsnd_pcm_pointer(struct snd_pcm_substream *ss)
{
	struct vsnd_stream *st = ss->runtime->private_data;
	snd_pcm_uframes_t pos;

	spin_lock(&st->lock);
	pos = st->hw_ptr;
	spin_unlock(&st->lock);
	return pos;
}

static const struct snd_pcm_ops vsnd_pcm_ops = {
	.open		= vsnd_pcm_open,
	.close		= vsnd_pcm_close,
	.hw_params	= vsnd_pcm_hw_params,
	.prepare	= vsnd_pcm_prepare,
	.trigger	= vsnd_pcm_trigger,
	.sync_stop	= vsnd_pcm_sync_stop,
	.pointer	= vsnd_pcm_pointer,
};

/* ------------------------------------------------------------------ */
/* Mixer control: "Capture Volume", integer 0..100                     */
/* ------------------------------------------------------------------ */

static int vsnd_vol_info(struct snd_kcontrol *kc,
			 struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	uinfo->count = 1;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = 100;
	uinfo->value.integer.step = 1;
	return 0;
}

static int vsnd_vol_get(struct snd_kcontrol *kc,
			struct snd_ctl_elem_value *uval)
{
	struct vsnd *vs = snd_kcontrol_chip(kc);

	spin_lock_irq(&vs->mixer_lock);
	uval->value.integer.value[0] = vs->volume;
	spin_unlock_irq(&vs->mixer_lock);
	return 0;
}

/* put: return 1 if the value changed (the core then notifies readers). */
static int vsnd_vol_put(struct snd_kcontrol *kc,
			struct snd_ctl_elem_value *uval)
{
	struct vsnd *vs = snd_kcontrol_chip(kc);
	long v = uval->value.integer.value[0];
	int changed;

	if (v < 0 || v > 100)
		return -EINVAL;
	spin_lock_irq(&vs->mixer_lock);
	changed = vs->volume != v;
	WRITE_ONCE(vs->volume, v);
	spin_unlock_irq(&vs->mixer_lock);
	return changed;
}

static const struct snd_kcontrol_new vsnd_vol_ctl = {
	.iface	= SNDRV_CTL_ELEM_IFACE_MIXER,
	.name	= "Capture Volume",
	.info	= vsnd_vol_info,
	.get	= vsnd_vol_get,
	.put	= vsnd_vol_put,
};

/* ------------------------------------------------------------------ */
/* /proc/asound/cardN/vsnd                                             */
/* ------------------------------------------------------------------ */

static void vsnd_proc_read(struct snd_info_entry *entry,
			   struct snd_info_buffer *buf)
{
	struct vsnd *vs = entry->private_data;

	snd_iprintf(buf, "playback_frames %lld\nplayback_periods %d\n",
		    atomic64_read(&vs->frames[SNDRV_PCM_STREAM_PLAYBACK]),
		    atomic_read(&vs->periods[SNDRV_PCM_STREAM_PLAYBACK]));
	snd_iprintf(buf, "playback_last_peak %u\n", READ_ONCE(vs->last_peak));
	snd_iprintf(buf, "capture_frames %lld\ncapture_periods %d\n",
		    atomic64_read(&vs->frames[SNDRV_PCM_STREAM_CAPTURE]),
		    atomic_read(&vs->periods[SNDRV_PCM_STREAM_CAPTURE]));
	snd_iprintf(buf, "capture_volume %d\n", READ_ONCE(vs->volume));
}

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

static int vsnd_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct snd_card *card;
	struct vsnd *vs;
	int ret;

	/*
	 * snd_devm_card_new(): the card is freed automatically on unbind;
	 * the driver data (struct vsnd) lives in card->private_data.
	 */
	ret = snd_devm_card_new(dev, index, id, THIS_MODULE, sizeof(*vs),
				&card);
	if (ret < 0)
		return dev_err_probe(dev, ret, "cannot create card\n");
	vs = card->private_data;
	vs->card = card;
	vs->volume = 100;
	spin_lock_init(&vs->mixer_lock);

	strscpy(card->driver, VSND_DRIVER, sizeof(card->driver));
	strscpy(card->shortname, "SDK vsnd", sizeof(card->shortname));
	scnprintf(card->longname, sizeof(card->longname),
		  "SDK virtual sound card at %s", dev_name(dev));
	strscpy(card->mixername, "vsnd mixer", sizeof(card->mixername));

	/* PCM device 0: 1 playback + 1 capture substream. */
	ret = snd_pcm_new(card, "vsnd PCM", 0, 1, 1, &vs->pcm);
	if (ret < 0)
		return ret;
	vs->pcm->private_data = vs;
	strscpy(vs->pcm->name, "vsnd PCM", sizeof(vs->pcm->name));
	snd_pcm_set_ops(vs->pcm, SNDRV_PCM_STREAM_PLAYBACK, &vsnd_pcm_ops);
	snd_pcm_set_ops(vs->pcm, SNDRV_PCM_STREAM_CAPTURE, &vsnd_pcm_ops);
	/*
	 * Managed buffer: the core allocates rt->dma_area at hw_params and
	 * frees it at hw_free/close. VMALLOC because no device does DMA here.
	 */
	ret = snd_pcm_set_managed_buffer_all(vs->pcm, SNDRV_DMA_TYPE_VMALLOC,
					     NULL, 0, 0);
	if (ret < 0)
		return ret;

	ret = snd_ctl_add(card, snd_ctl_new1(&vsnd_vol_ctl, vs));
	if (ret < 0)
		return ret;

	ret = snd_card_ro_proc_new(card, "vsnd", vs, vsnd_proc_read);
	if (ret < 0)
		return ret;

	/* Last: makes /dev/snd/... visible to user space. */
	ret = snd_card_register(card);
	if (ret < 0)
		return ret;

	platform_set_drvdata(pdev, card);
	dev_info(dev, "card %d registered: %s\n", card->number,
		 card->longname);
	return 0;
}

/*
 * System sleep. Since 5.1 the PCM core suspends running streams itself
 * (trigger SUSPEND) from the PCM device's own PM callbacks; the card
 * driver only reports the power state, saves codec registers and, on
 * resume, restores them. Not exercised in the lab (see XII.19).
 */
static int vsnd_suspend(struct device *dev)
{
	struct snd_card *card = dev_get_drvdata(dev);

	snd_power_change_state(card, SNDRV_CTL_POWER_D3hot);
	return 0;
}

static int vsnd_resume(struct device *dev)
{
	struct snd_card *card = dev_get_drvdata(dev);

	snd_power_change_state(card, SNDRV_CTL_POWER_D0);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(vsnd_pm_ops, vsnd_suspend, vsnd_resume);

static const struct platform_device_id vsnd_ids[] = {
	{ .name = VSND_DRIVER },
	{ }
};
MODULE_DEVICE_TABLE(platform, vsnd_ids);

static struct platform_driver vsnd_driver = {
	.probe		= vsnd_probe,
	.id_table	= vsnd_ids,
	.driver		= {
		.name	= VSND_DRIVER,
		.pm	= pm_sleep_ptr(&vsnd_pm_ops),
	},
};

/*
 * A virtual card has no bus to be discovered on: like snd-dummy, the
 * module creates its own platform device. A real card is created by its
 * bus (PCI, USB, DT/ACPI platform device) and uses module_*_driver().
 */
static struct platform_device *vsnd_pdev;

static int __init vsnd_init(void)
{
	int ret;

	ret = platform_driver_register(&vsnd_driver);
	if (ret)
		return ret;
	vsnd_pdev = platform_device_register_simple(VSND_DRIVER,
						    PLATFORM_DEVID_NONE,
						    NULL, 0);
	if (IS_ERR(vsnd_pdev)) {
		platform_driver_unregister(&vsnd_driver);
		return PTR_ERR(vsnd_pdev);
	}
	return 0;
}

static void __exit vsnd_exit(void)
{
	platform_device_unregister(vsnd_pdev);
	platform_driver_unregister(&vsnd_driver);
}

module_init(vsnd_init);
module_exit(vsnd_exit);

MODULE_DESCRIPTION("SDK template: minimal ALSA card (hrtimer-driven PCM)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
