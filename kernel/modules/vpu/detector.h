/* SPDX-License-Identifier: GPL-2.0 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/workqueue.h>
#define INPUT_BYTES 567000
#define OUTPUT_BYTES 790400
#define FRAME_OFFSET 0xb12000
static dma_addr_t scratch;
static void *cpu, *features;
static phys_addr_t binary;
static atomic_t occupied = ATOMIC_INIT(0);
static bool ready;
static DEFINE_MUTEX(job_lock);
static DEFINE_MUTEX(submit_lock);
