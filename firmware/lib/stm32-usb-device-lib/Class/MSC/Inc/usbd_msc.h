/**
  ******************************************************************************
  * @file    usbd_msc.h
  * @author  MCD Application Team
  * @brief   Header for the usbd_msc.c file
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2015 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __USBD_MSC_H
#define __USBD_MSC_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include  "usbd_msc_bot.h"
#include  "usbd_msc_scsi.h"
#include  "usbd_ioreq.h"

/** @addtogroup USBD_MSC_BOT
  * @{
  */

/** @defgroup USBD_MSC
  * @brief This file is the Header file for usbd_msc.c
  * @{
  */


/** @defgroup USBD_BOT_Exported_Defines
  * @{
  */
/* MSC Class Config */
#ifndef MSC_MEDIA_PACKET
#define MSC_MEDIA_PACKET             512U
#endif /* MSC_MEDIA_PACKET */

/* 4ms local addition: the most bytes moved in one transfer when the storage
   layer hands out its memory directly (GetDirectBuffer). Also limited to 1023
   packets, the size of the core's PKTCNT field. */
#ifndef MSC_DIRECT_MAX_XFER
#define MSC_DIRECT_MAX_XFER          (128U * 1024U)
#endif /* MSC_DIRECT_MAX_XFER */

#define MSC_MAX_FS_PACKET            0x40U
#define MSC_MAX_HS_PACKET            0x200U

#define BOT_GET_MAX_LUN              0xFE
#define BOT_RESET                    0xFF
#define USB_MSC_CONFIG_DESC_SIZ      32

#ifndef MSC_EPIN_ADDR
#define MSC_EPIN_ADDR                0x81U
#endif /* MSC_EPIN_ADDR */

#ifndef MSC_EPOUT_ADDR
#define MSC_EPOUT_ADDR               0x01U
#endif /* MSC_EPOUT_ADDR */

#ifndef MSC_BOT_MAX_LUN
#define MSC_BOT_MAX_LUN              0x2U
#endif /* MSC_BOT_MAX_LUN */

/**
  * @}
  */

/** @defgroup USB_CORE_Exported_Types
  * @{
  */
typedef struct _USBD_STORAGE
{
  int8_t (* Init)(uint8_t lun);
  int8_t (* GetCapacity)(uint8_t lun, uint32_t *block_num, uint16_t *block_size);
  int8_t (* IsReady)(uint8_t lun);
  int8_t (* IsWriteProtected)(uint8_t lun);
  int8_t (* Read)(uint8_t lun, uint8_t *buf, uint32_t blk_addr, uint16_t blk_len);
  int8_t (* Write)(uint8_t lun, uint8_t *buf, uint32_t blk_addr, uint16_t blk_len);
  int8_t (* GetMaxLun)(void);
  int8_t *pInquiry;
  /* 4ms local addition: notified when the host ejects the medium
     (SCSI START_STOP_UNIT with START=0, LOEJ=1). May be NULL. */
  int8_t (* Eject)(uint8_t lun);

  /* 4ms local addition: return nonzero once after the medium has been put back,
     so the host is told MEDIUM_HAVE_CHANGED and re-reads the drive rather than
     assuming it still holds what it saw last. May be NULL. */
  int8_t (* MediumChanged)(uint8_t lun);

  /* 4ms local addition: zero-copy READ/WRITE. Return the address of blk_len
     blocks starting at blk_addr, for the USB core to transfer to or from
     directly (word-aligned, and reachable by the OTG DMA when it is on), or
     NULL to go through Read/Write and bot_data instead. is_write is nonzero
     when the host is about to write the blocks. May be NULL. */
  uint8_t *(* GetDirectBuffer)(uint8_t lun, uint32_t blk_addr, uint32_t blk_len, uint8_t is_write);

} USBD_StorageTypeDef;

typedef struct
{
  uint16_t size;
  uint32_t nbr;
  uint32_t addr;
  uint32_t len;
} USBD_MSC_BOT_LUN_TypeDef;

typedef struct
{
  uint32_t                 max_lun;
  uint32_t                 interface;
  uint8_t                  bot_state;
  uint8_t                  bot_status;
  uint32_t                 bot_data_length;
  uint8_t                  bot_data[MSC_MEDIA_PACKET];
  uint32_t                 bot_direct_len; /* 4ms: bytes of the OUT transfer in flight that go straight to the medium, 0 if into bot_data */
  USBD_MSC_BOT_CBWTypeDef  cbw;
  USBD_MSC_BOT_CSWTypeDef  csw;

  USBD_SCSI_SenseTypeDef   scsi_sense [SENSE_LIST_DEEPTH];
  uint8_t                  scsi_sense_head;
  uint8_t                  scsi_sense_tail;
  uint8_t                  scsi_medium_state;

  USBD_MSC_BOT_LUN_TypeDef scsi_blk[MSC_BOT_MAX_LUN + 1U];
} USBD_MSC_BOT_HandleTypeDef;

/* Structure for MSC process */
extern USBD_ClassTypeDef  USBD_MSC;
#define USBD_MSC_CLASS    &USBD_MSC

uint8_t  USBD_MSC_RegisterStorage(USBD_HandleTypeDef   *pdev,
                                  USBD_StorageTypeDef *fops);
/**
  * @}
  */

/**
  * @}
  */

#ifdef __cplusplus
}
#endif

#endif  /* __USBD_MSC_H */
/**
  * @}
  */
