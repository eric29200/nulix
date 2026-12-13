#include <drivers/block/ide.h>
#include <x86/io.h>
#include <stderr.h>
#include <stdio.h>

/*
 * Check drive status and ack interrupt.
 */
static int ide_check_status(struct ide_drive *drive, uint8_t good)
{
	uint8_t stat, err = 0;

	/* reading status acks interrupt */
	stat = inb(HWIF(drive)->io_base + ATA_REG_STATUS);
	if (ATA_OK_STAT(stat, good, ATA_SR_BSY | ATA_SR_DF | ATA_SR_ERR))
		return 0;

	if (stat & ATA_SR_ERR)
		err = inb(HWIF(drive)->io_base + ATA_REG_ERROR);

	printk("ide: i/o error on drive %s, status = 0x%x, error = 0x%x\n", drive->name, stat, err);
	return -EIO;
}

/*
 * PIO read interrupt : a sector is available.
 */
static ide_state_t ide_read_intr(struct ide_drive *drive, struct request *req)
{
	if (ide_check_status(drive, ATA_SR_DRQ))
		return ide_error;

	/* read sector */
	ide_input_data(drive, req);
	ide_next_sector(req);

	/* wait for next sector */
	if (!req->nr_sectors)
		return ide_done;

	ide_set_handler(drive, ide_read_intr);
	return ide_started;
}

/*
 * PIO write interrupt : a sector has been written.
 */
static ide_state_t ide_write_intr(struct ide_drive *drive, struct request *req)
{
	if (ide_check_status(drive, req->nr_sectors > 1 ? ATA_SR_DRQ : ATA_SR_DRDY))
		return ide_error;

	/* write next sector */
	ide_next_sector(req);
	if (!req->nr_sectors)
		return ide_done;

	ide_output_data(drive, req);
	ide_set_handler(drive, ide_write_intr);
	return ide_started;
}

/*
 * DMA interrupt : transfer is finished.
 */
static ide_state_t ide_dma_intr(struct ide_drive *drive, struct request *req)
{
	int ret;

	/* end dma */
	drive->waiting_for_dma = 0;
	ret = ide_dmaproc(drive, req, ide_dma_end);

	/* check status */
	if (ide_check_status(drive, ATA_SR_DRDY) || ret)
		return ide_error;

	return ide_done;
}

/*
 * Do read/write in PIO mode.
 */
static ide_state_t ide_do_rw_disk_pio(struct ide_drive *drive, struct request *req)
{
	/* issue read command */
	if (req->cmd == READ) {
		ide_set_handler(drive, ide_read_intr);
		outb(HWIF(drive)->io_base + ATA_REG_COMMAND, ATA_CMD_READ_PIO);
		return ide_started;
	}

	/* issue write command */
	outb(HWIF(drive)->io_base + ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);
	if (ide_wait_stat(drive, ATA_SR_DRQ, ATA_SR_BSY | ATA_SR_ERR)) {
		printk("ide_do_rw_disk_pio: no DRQ on drive %s after issuing write\n", drive->name);
		return ide_error;
	}

	/* write first sector */
	ide_output_data(drive, req);
	ide_set_handler(drive, ide_write_intr);
	return ide_started;
}

/*
 * Do read/write.
 */
ide_state_t ide_do_rw_disk(struct ide_drive *drive, struct request *req, uint32_t block)
{
	/* check command */
	if (req->cmd != READ && req->cmd != WRITE) {
		printk("ide_do_rw_disk: can't handle request %x\n", req->cmd);
		HWIF(drive)->errors = IDE_MAX_ERRORS;
		return ide_error;
	}

	/* select sector */
	outb(HWIF(drive)->io_base + ATA_REG_HDDEVSEL, (drive->master ? 0xE0 : 0xF0) | ((block >> 24) & 0x0F));
	outb(HWIF(drive)->io_base + ATA_REG_FEATURES, 0);
	outb(HWIF(drive)->io_base + ATA_REG_SECCOUNT0, req->nr_sectors);
	outb(HWIF(drive)->io_base + ATA_REG_LBA0, (uint8_t) block);
	outb(HWIF(drive)->io_base + ATA_REG_LBA1, (uint8_t) (block >> 8));
	outb(HWIF(drive)->io_base + ATA_REG_LBA2, (uint8_t) (block >> 16));

	/* try dma first */
	if (ide_can_dma(drive, req) && ide_dmaproc(drive, req, req->cmd == READ ? ide_dma_read : ide_dma_write) == 0) {
		drive->waiting_for_dma = 1;
		ide_set_handler(drive, ide_dma_intr);
		return ide_started;
	}

	/* or use pio mode */
	return ide_do_rw_disk_pio(drive, req);
}
