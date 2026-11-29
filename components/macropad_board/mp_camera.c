#include "mp_board_io.h"
#include "mp_bus.h"
#include "esp_board_manager_includes.h"
#include "esp_video_ioctl.h"
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/* Never reserve CSI buffers at keyboard boot. Board Manager reference-counts
 * the MIPI LDO shared with the live LCD. Only the owner closes the video node. */
esp_err_t mp_camera_capture(mp_camera_frame_fn consume, void *arg)
{
    static bool busy;
    if (__atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) return ESP_ERR_INVALID_STATE;
    const char *name = ESP_BOARD_DEVICE_NAME_CAMERA;
    dev_camera_handle_t *dev = NULL;
    esp_err_t err = esp_board_device_init(name);
    bool opened = err == ESP_OK, streaming = false;
    int fd = -1;
    struct v4l2_format fmt = {.type=V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .fmt.pix={.width=1920, .height=1080, .pixelformat=V4L2_PIX_FMT_RGB565}};
    enum v4l2_buf_type type = fmt.type;
    struct v4l2_requestbuffers req = {.count=2, .type=type, .memory=V4L2_MEMORY_MMAP};
    void *buffers[2] = {0}; size_t lengths[2] = {0};
    struct timeval timeout = {.tv_sec=2};
    if (!opened) goto done;
    err = esp_board_device_get_handle(name, (void **)&dev);
    if (err != ESP_OK) goto done;
    err = ESP_FAIL;
    if (!dev || (fd = open(dev->dev_path, O_RDWR)) < 0 || ioctl(fd, VIDIOC_S_FMT, &fmt) ||
        fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_RGB565 || ioctl(fd, VIDIOC_S_DQBUF_TIMEOUT, &timeout) ||
        ioctl(fd, VIDIOC_REQBUFS, &req) || req.count != 2) goto done;
    for (unsigned i = 0; i < req.count; ++i) {
        struct v4l2_buffer b = {.type=type, .memory=req.memory, .index=i};
        if (ioctl(fd, VIDIOC_QUERYBUF, &b)) goto done;
        lengths[i] = b.length;
        buffers[i] = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (!buffers[i] || buffers[i] == MAP_FAILED || ioctl(fd, VIDIOC_QBUF, &b)) goto done;
    }
    if (ioctl(fd, VIDIOC_STREAMON, &type)) goto done;
    streaming = true;
    struct v4l2_buffer b = {.type=type, .memory=req.memory};
    if (ioctl(fd, VIDIOC_DQBUF, &b) || b.index >= req.count || !b.bytesused || b.bytesused > lengths[b.index]) goto done;
    if (consume) consume(buffers[b.index], b.bytesused, fmt.fmt.pix.width, fmt.fmt.pix.height, arg);
    err = ESP_OK;
done:
    if (streaming && ioctl(fd, VIDIOC_STREAMOFF, &type)) err = ESP_FAIL;
    for (unsigned i=0; i<2; ++i) if (buffers[i] && buffers[i] != MAP_FAILED && munmap(buffers[i], lengths[i])) err = ESP_FAIL;
    if (fd >= 0 && close(fd)) err = ESP_FAIL;
    if (opened && esp_board_device_deinit(name) != ESP_OK) err = ESP_FAIL;
    mp_bus_report(MP_CAMERA, err, err == ESP_OK ? fmt.fmt.pix.width : 0, err == ESP_OK ? fmt.fmt.pix.height : 0);
    __atomic_clear(&busy, __ATOMIC_RELEASE);
    return err;
}
