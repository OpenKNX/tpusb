// The real NCM class of the installed TinyUSB library, compiled on the PC (path: scripts/pc_build.py). Without the
// library (NCM_SRC missing) the file stays empty and test_ncm.cpp is omitted.
#ifdef NCM_SRC
    #define CFG_TUSB_CONFIG_FILE "tusb_config_host.h"
    #include NCM_SRC
#endif
