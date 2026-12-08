# 60-v4l2: a minimal V4L2 capture driver

- `vvid.c`: platform driver registering a `v4l2_device`, a `video_device`
  (/dev/videoN) and a `vb2_queue` with `vb2_vmalloc_memops`. A kernel thread
  produces 30 frames/s of color bars (YUYV or GREY, 320x240 or 640x480);
  controls BRIGHTNESS and HFLIP (`v4l2_ctrl_handler`); MMAP, USERPTR, DMABUF
  and read() I/O through the vb2 helpers; reference-counted release so an
  open file can outlive the unbind.
- `user/vidtest.c`: QUERYCAP/ENUM_FMT/S_FMT/REQBUFS/mmap/QBUF/DQBUF/STREAMON
  and S_CTRL with the raw ioctls (no v4l-utils needed).
- Real hardware: `vb2_dma_contig_memops`, program each buffer's DMA address
  into the capture engine, complete buffers from the frame-end interrupt; the
  sensor is a separate I2C `v4l2_subdev` linked via fwnode endpoints and the
  media controller (see drivers/media/platform/ and the vivid/vimc drivers).
