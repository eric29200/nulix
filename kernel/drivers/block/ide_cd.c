#include <drivers/block/ide.h>
#include <x86/io.h>
#include <stderr.h>
#include <stdio.h>
#include <dev.h>

#define CD_FRAMESIZE		2048
#define SECTOR_SIZE		512
#define SECTOR_BITS		9
#define SECTORS_PER_FRAME	(CD_FRAMESIZE / SECTOR_SIZE)
#define MAX_PIO_FRAMES		16

/*
 * Check drive status and ack interrupt.
 */
static int cdrom_check_status(struct ide_drive *drive, uint8_t *stat)
{
	/* reading status acks interrupt */
	*stat = inb(HWIF(drive)->io_base + ATA_REG_STATUS);
	if (!(*stat & (ATA_SR_BSY | ATA_SR_ERR)))
		return 0;

	printk("ide: i/o error on drive %s, status = 0x%x, error = 0x%x\n",
		drive->name, *stat, inb(HWIF(drive)->io_base + ATA_REG_ERROR));
	return -EIO;
}

/*
 * DMA interrupt : transfer is finished.
 */
static ide_state_t cdrom_dma_intr(struct ide_drive *drive, struct request *req)
{
	uint8_t stat;
	int ret;

	/* end dma */
	drive->waiting_for_dma = 0;
	ret = ide_dmaproc(drive, req, ide_dma_end);

	/* check status */
	if (cdrom_check_status(drive, &stat) || ret)
		return ide_error;

	return ide_done;
}

/*
 * PIO interrupt : some data are available, or command is finished.
 */
static ide_state_t cdrom_read_intr(struct ide_drive *drive, struct request *req)
{
	struct ide_hwif *hwif = HWIF(drive);
	uint32_t block, len;
	char buf[SECTOR_SIZE];
	uint8_t stat;

	if (cdrom_check_status(drive, &stat))
		return ide_error;

	/* command is finished : send another one if request is not */
	if (!(stat & ATA_SR_DRQ)) {
		if (!req->nr_sectors)
			return ide_done;

		/* this command didn't transfer anything */
		if (!hwif->cd_progress) {
			printk("ide: no data from drive %s\n", drive->name);
			return ide_error;
		}

		block = drive->part[minor(req->rq_dev) & PARTITION_MINOR_MASK].start_sect + req->sector;
		return ide_do_rw_cdrom(drive, req, block);
	}

	/* get transfer length */
	len = inb(hwif->io_base + ATA_REG_LBA1) + 256 * inb(hwif->io_base + ATA_REG_LBA2);

	/* read sectors */
	for (; len >= SECTOR_SIZE; len -= SECTOR_SIZE) {
		/* throw away sectors before and after request */
		if (hwif->nr_skip || !req->nr_sectors) {
			ide_input_data_buf(drive, buf, SECTOR_SIZE);
			if (hwif->nr_skip)
				hwif->nr_skip--;
			continue;
		}

		ide_input_data(drive, req);
		ide_next_sector(req);
		hwif->cd_progress = 1;
	}

	/* throw away remaining data */
	for (; len > 0; len -= len > 1 ? 2 : 1)
		inw(hwif->io_base + ATA_REG_DATA);

	/* wait for more data or for the end of the command */
	ide_set_handler(drive, cdrom_read_intr);
	return ide_started;
}

/*
 * Do read/write.
 */
ide_state_t ide_do_rw_cdrom(struct ide_drive *drive, struct request *req, uint32_t block)
{
	struct ide_hwif *hwif = HWIF(drive);
	uint32_t frame, nr_frames;
	uint8_t cmd[12] = { 0 };
	int dma = 0;

	/* read only */
	if (req->cmd != READ) {
		printk("ide_do_rw_cdrom: can't handle request %x\n", req->cmd);
		hwif->errors = IDE_MAX_ERRORS;
		return ide_error;
	}

	/* command must start on a cdrom block boundary */
	hwif->nr_skip = block % SECTORS_PER_FRAME;
	hwif->cd_progress = 0;
	frame = block / SECTORS_PER_FRAME;
	nr_frames = (hwif->nr_skip + req->nr_sectors + SECTORS_PER_FRAME - 1) / SECTORS_PER_FRAME;

	/* use dma if request is made of full frames */
	if (ide_can_dma(drive, req) && !hwif->nr_skip && req->nr_sectors % SECTORS_PER_FRAME == 0)
		dma = ide_dmaproc(drive, req, ide_dma_read) == 0;

	/* limit pio transfers (next frames will be read by another command) */
	if (!dma && nr_frames > MAX_PIO_FRAMES)
		nr_frames = MAX_PIO_FRAMES;

	/* issue packet command */
	outb(hwif->io_base + ATA_REG_FEATURES, dma);
	outb(hwif->io_base + ATA_REG_LBA1, (MAX_PIO_FRAMES * CD_FRAMESIZE) & 0xFF);
	outb(hwif->io_base + ATA_REG_LBA2, (MAX_PIO_FRAMES * CD_FRAMESIZE) >> 8);
	outb(hwif->io_base + ATA_REG_COMMAND, ATA_CMD_PACKET);

	/* wait for DRQ */
	if (ide_wait_stat(drive, ATA_SR_DRQ, ATA_SR_BSY | ATA_SR_ERR)) {
		printk("ide_do_rw_cdrom: no DRQ on drive %s after issuing packet command\n", drive->name);
		return ide_error;
	}

	/* prepare read command */
	cmd[0] = 0x28;
	cmd[2] = (frame >> 24) & 0xFF;
	cmd[3] = (frame >> 16) & 0xFF;
	cmd[4] = (frame >> 8) & 0xFF;
	cmd[5] = frame & 0xFF;
	cmd[7] = nr_frames >> 8;
	cmd[8] = nr_frames & 0xFF;

	/* send it */
	drive->waiting_for_dma = dma;
	ide_set_handler(drive, dma ? cdrom_dma_intr : cdrom_read_intr);
	outsw(hwif->io_base + ATA_REG_DATA, cmd, 6);
	if (dma)
		ide_dmaproc(drive, req, ide_dma_begin);

	return ide_started;
}
