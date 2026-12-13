/*
 * Copyright (C) Youness Alaoui (KaKaRoTo)
 *
 * This software is distributed under the terms of the GNU General Public
 * License ("GPL") version 3, as published by the Free Software Foundation.
 */

#ifndef __RSXUTIL_H__
#define __RSXUTIL_H__

#include <rsx/rsx.h>
#include <ppu-types.h>

#define CB_SIZE         0x100000
/* 8 MB mapped RSX IO space: 1 MB command buffer + double-buffered dynamic 2D vertex pools */
#define HOST_SIZE       (8 * 1024 * 1024)
#define RSX_NUM_BUFFERS 3

typedef struct
{
  int height;
  int width;
  int id;
  uint32_t *ptr;
  uint32_t offset;
} rsxBuffer;

void waitFlip (void);
int flip (gcmContextData *context, s32 buffer);
int makeBuffer (rsxBuffer * buffer, u16 width, u16 height, int id);
void freeBuffer (rsxBuffer * buffer);
void waitRSXIdle (gcmContextData *context);
int getResolution (u16 *width, u16 *height);
gcmContextData *initScreen (void *host_addr, u32 size);
void setRenderTarget(gcmContextData *context, rsxBuffer *buffer);

#endif /* __RSXUTIL_H__ */
