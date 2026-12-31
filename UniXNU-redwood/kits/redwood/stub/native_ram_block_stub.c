/* Bring-up stand-in for the RAM data volume provider. The real archive seeds the Data
 * volume from the IPSW; without it the kernel boots but cannot mount the data volume. */
#include <stdint.h>
#include <stddef.h>

int native_ram_block_volume_seed(void *volume, void *callback) { (void)volume; (void)callback; return -1; }
int native_ram_block_gpu_addon(void) { return -1; }
void native_ram_block_dump_stats(void) { }
