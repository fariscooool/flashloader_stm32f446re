#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_flashloader.c"

static uint32_t test_vector[2];
static fl_status_t read_status = FL_OK;

fl_status_t fl_flash_read(fl_region_t region, uint32_t addr, void *buf, uint32_t len)
{
    assert(region == FL_REGION_MCU);
    assert(addr == MCU_APP_START_ADDRESS);
    assert(len == sizeof(test_vector));
    if (read_status == FL_OK)
    {
        memcpy(buf, test_vector, len);
    }
    return read_status;
}

int main(void)
{
    test_vector[0] = MCU_RAM_END_ADDRESS + 1U;
    test_vector[1] = MCU_APP_START_ADDRESS + 0x201U;
    assert(vector_looks_valid());

    test_vector[0] += 8U;
    assert(!vector_looks_valid());
    test_vector[0] = MCU_RAM_START_ADDRESS;
    assert(!vector_looks_valid());
    test_vector[0] = MCU_RAM_END_ADDRESS - 3U;
    assert(!vector_looks_valid());
    test_vector[0] = MCU_RAM_END_ADDRESS + 1U;

    test_vector[1] &= ~1U;
    assert(!vector_looks_valid());
    test_vector[1] = MCU_APP_START_ADDRESS - 1U;
    assert(!vector_looks_valid());
    test_vector[1] = MCU_APP_START_ADDRESS + 0x201U;
    read_status = FL_EIO;
    assert(!vector_looks_valid());
    puts("app vector tests passed");
    return 0;
}
