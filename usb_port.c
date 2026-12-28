#include "sdkconfig.h"
#if CONFIG_IDF_TARGET_ESP32S3
#include "hal/usb_dwc_ll.h"

// Read-only sampling. The IDF host driver exclusively owns interrupt
// acknowledgement, reset and port power. Neither bit measures VBUS voltage.
unsigned cloud_usb_root_state(void) {
    usb_dwc_dev_t *hw = USB_DWC_LL_GET_HW(0);
    return (usb_dwc_ll_hprt_get_conn_status(hw) ? 1u : 0u) |
           (usb_dwc_ll_hprt_get_port_en(hw) ? 2u : 0u);
}
#endif
