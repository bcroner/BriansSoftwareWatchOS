#ifndef VIRTIO_KBD_H
#define VIRTIO_KBD_H

void virtio_kbd_init(void);
int virtio_kbd_poll_key(void);

#endif
