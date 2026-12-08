# 59-alsa: a minimal ALSA sound card

- `vsnd.c`: platform driver creating one card (`snd_devm_card_new`), one PCM
  device with a playback and a capture substream (`snd_pcm_ops`: open, close,
  hw_params, prepare, trigger, sync_stop, pointer), managed vmalloc buffers,
  a "Capture Volume" mixer control and `/proc/asound/cardN/vsnd`.
  An hrtimer plays the role of the DMA period interrupt: playback computes the
  peak of each period, capture writes a sawtooth scaled by the volume.
- `user/pcmtest.c`: control + PCM access through the raw ioctls (no alsa-lib).
- Real hardware: replace the hrtimer by the DMA interrupt, use
  `SNDRV_DMA_TYPE_DEV` buffers and read the DMA position in `.pointer`.
  For an I2S controller + codec on a SoC, write ASoC component/DAI drivers
  instead and describe the link with `simple-audio-card` or `audio-graph-card2`.
