#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <inttypes.h>
#include <stdarg.h>
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_continuous.h"
#include "esp_chip_info.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_flash_partitions.h"
// #include "esp_heap_caps.h"
// #include "esp_heap_trace.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_sntp.h"
#include "esp_timer.h"
// #include "esp_system.h"
#include "esp_wifi.h"
#include "esp_sleep.h"
#include "nvs_flash.h"
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
#include <freertos/event_groups.h>
#include "driver/gpio.h"
#include "mqtt_client.h"
// #include "onewire.h"
// #include "ds18x20.h"
#include "onewire_bus.h"
#include "ds18b20.h"
// #include "sdkconfig.h"
// #include "lwip/err.h"
// #include "lwip/sys.h"
#include <cJSON.h>
#include "uthash.h"
#include "uthash_macro.h"
#include "include_funcs.h"

#define EXAMPLE_ESP_MAXIMUM_RETRY CONFIG_ESP_MAXIMUM_RETRY
#define EXAMPLE_ESP_AP_SSID CONFIG_ESP_AP_SSID
#define EXAMPLE_ESP_AP_CHANNEL CONFIG_ESP_AP_CHANNEL
#define EXAMPLE_ESP_MAX_STA_CONN CONFIG_ESP_MAX_STA_CONN

static EventGroupHandle_t s_wifi_event_group;
const int WIFI_CONNECTED_BIT = BIT0;
typedef struct OneBit {
    unsigned int bit : 1;
} onebit_t;
#define ONE_BIT_FIELD(value) ((onebit_t){.bit = (value)})

#define TAG_MQTT "MQTT"
// #define TAG_WS "WEBSOCKET"
#define TAG_GPIO "GPIO"
#define TAG_WIFI "WIFI_SETUP"
#define TAG_OTA "OTA"
#define TAG_HTTP "HTTP SERVER"
#define TAG_POWER "POWER"
#define TAG_NVS "NVS"
#define TAG_SYSTEM "SYSTEM"
#define TAG "GENERAL"

/*
static const char* HTML_FORM_part1 = R"literal(
<!DOCTYPE html>
<html>
<body>
<form action="/configure" method="post">
SSID: <input type="text" name="ssid"><br>
Password: <input type="password" name="password"><br>
<input type="submit" value="Submit credential change">
</form><form method="post" id="uploadForm" enctype="multipart/form-data">
firmware binary: <input id="fileInput" type="file" name="file"><br>
<input type="submit" value="Submit OTA">
</form>
<div>submit to

)literal";

static const char* HTML_FORM_part2 = R"literal(
</div><div id="prg">0%</div>
<script>
var hostip = ')literal";

static const char* HTML_FORM_part3 = R"literal(';
var prg = document.getElementById('prg');
var form = document.getElementById('uploadForm');
form.addEventListener('submit', function(event) {
    event.preventDefault(); // Prevent the default form submission
    var data = new FormData(form);
    var req = new XMLHttpRequest();
    var fileInput = document.getElementById('fileInput');
    var file = fileInput.files[0];
    var fsize = file.size;
    req.open('POST', 'http://' + hostip + '/ota?fsize=' + fsize.toString(), false);  
    req.addEventListener("load", transferComplete);
    req.addEventListener("error", transferFailed);
    req.upload.addEventListener('progress', p=>{
        let w = Math.round(p.loaded/p.total*100) + '%';
            if(p.lengthComputable){
                prg.innerHTML = w;
            }
    });
    req.send(data);
});
function transferComplete(evt) {
    console.log("The transfer is complete.");
}

function transferFailed(evt) {
    console.log("An error occurred while transferring the file.");
}
</script>
</body>
</html>

)literal";
*/

char gotip[16] = "255.255.255.255";
char *gotipptr = gotip;
static uint8_t s_retry_num = 0;
static esp_mqtt_client_handle_t mqtt_client;
const char *completeReqResponse = "Done!"; //"{\"status\": \"success\"}";
// #define NUM_HEAP_TRACE_RECORDS 100
// static heap_trace_record_t trace_record[NUM_HEAP_TRACE_RECORDS];


#define NVS_STORAGE_KEY_SIZE 13 //manually set according to value len above
#define NVS_STORAGE_VALUE_SIZE 80
typedef struct nvs_hashtable {
    char nvskey[NVS_STORAGE_KEY_SIZE];
    char nvsvalue[NVS_STORAGE_VALUE_SIZE];
    UT_hash_handle hh;
} nvs_hashtable_t;
nvs_hashtable_t *hash_nvs_stores = NULL;

typedef struct pin_hashtable_out {
    int p_i_current;
    int p_i_amblight;
    float p_i_ext_temp;
    unsigned int p_i_humanpresence : 1;
    int p_i_ch4;
    int p_i_co;
    unsigned int p_o_rly1switch : 1;
    unsigned int p_o_rly2switch : 1;
    unsigned int p_o_ch4switch : 1;
    unsigned int p_o_coswitch : 1;
    unsigned int p_o_humanpresenceswitch : 1;
    char *j_gotip;
    char *j_hostname;
} pin_hashtable_out_t;
pin_hashtable_out_t pin_hashtable_mqttout = {
    .p_i_current = 0,
    .p_i_amblight = 0,
    .p_i_ext_temp = 0,
    .p_i_humanpresence = 0,
    .p_i_ch4 = 0,
    .p_i_co = 0,
    .p_o_rly1switch = 0,
    .p_o_rly2switch = 0,
    .p_o_ch4switch = 0,
    .p_o_coswitch = 0,
    .p_o_humanpresenceswitch = 0,
    .j_gotip = 0,
    .j_hostname = 0
};

const char *nvschkkeyarray[] = {"wifissid", "wifipass", "mqttsvraddr", "mqttpubtopic", "mqttsubtopic", "ntpsvraddr", "hostname"}; //
u_int8_t nvschkkey_array_length = sizeof(nvschkkeyarray) / sizeof(nvschkkeyarray[0]);


void initialize_get_nvs_stores() {
    nvs_handle_t nvs_handle;
    u_int8_t loopi;
    char temp_nvs_storage[NVS_STORAGE_VALUE_SIZE];
    char *temp_nvs_storageptr = temp_nvs_storage;
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    size_t var_nvs_value_storage_length; // = sizeof(temp_nvs_storage);
    ret = nvs_open("storage", NVS_READWRITE, &nvs_handle);
    nvs_close(nvs_handle);
    ret = nvs_open("storage", NVS_READONLY, &nvs_handle);
    customlog(ret, 1, TAG_NVS, "initialize_get_nvs_stores: %s", esp_err_to_name(ret) );
    if (ret == ESP_OK) {
        for (loopi=0;loopi<nvschkkey_array_length;loopi++) {
            ret = nvs_get_str(nvs_handle, nvschkkeyarray[loopi], NULL, &var_nvs_value_storage_length);
            ret = nvs_get_str(nvs_handle, nvschkkeyarray[loopi], temp_nvs_storageptr, &var_nvs_value_storage_length);
            customlog(ret, 0, TAG_NVS, "reading %s from NVS value %s: %s", nvschkkeyarray[loopi], is_empty_char(temp_nvs_storageptr) ? "" : temp_nvs_storageptr, esp_err_to_name(ret));
            HASHTABLE_ADD(hash_nvs_stores, nvschkkeyarray[loopi], (ret==ESP_OK) ? (is_empty_char(temp_nvs_storageptr) ? "" : temp_nvs_storageptr) : "");
            memset(temp_nvs_storageptr, '\0', strlen(temp_nvs_storageptr)*sizeof(char));
        }
        nvs_close(nvs_handle);
    }
}

struct wifimode_if_struc_t {
    wifi_mode_t wifimode;
    char texual_wifi_mode[16];
    char netif_texual[2][16];
    esp_netif_t *netif[2];
};
struct wifimode_if_struc_t global_wifimode_struct = {
    .wifimode=WIFI_MODE_NULL,
    .texual_wifi_mode="",
    .netif_texual[0]="",
    .netif_texual[1]="",
    .netif[0]=NULL,
    .netif[1]=NULL
};
void wifimode_hash_table(wifi_mode_t wifi_mode, struct wifimode_if_struc_t *tp_struct) {
    tp_struct->wifimode = wifi_mode;
    switch (wifi_mode) {
        case WIFI_MODE_NULL:
            strcpy(tp_struct->texual_wifi_mode, "WIFI_MODE_NULL");
            break;
        case WIFI_MODE_STA:
            strcpy(tp_struct->texual_wifi_mode, "WIFI_MODE_STA");
            strcpy(tp_struct->netif_texual[0], "WIFI_STA_DEF");
            break;
        case WIFI_MODE_AP:
            strcpy(tp_struct->texual_wifi_mode, "WIFI_MODE_AP");
            strcpy(tp_struct->netif_texual[0], "WIFI_AP_DEF");
            break;
        case WIFI_MODE_APSTA:
            strcpy(tp_struct->texual_wifi_mode, "WIFI_MODE_APSTA");
            strcpy(tp_struct->netif_texual[0], "WIFI_AP_DEF");
            strcpy(tp_struct->netif_texual[1], "WIFI_STA_DEF");
            break;
        case WIFI_MODE_NAN:
            strcpy(tp_struct->texual_wifi_mode, "WIFI_MODE_NAN");
            strcpy(tp_struct->netif_texual[0], "WIFI_NAN_DEF");
            break;
        case WIFI_MODE_MAX:
            strcpy(tp_struct->texual_wifi_mode, "WIFI_MODE_MAX");
            strcpy(tp_struct->netif_texual[0], "WIFI_AP_DEF");
            break;
        default:
            strcpy(tp_struct->texual_wifi_mode, "DEFAULT");
            strcpy(tp_struct->netif_texual[0], "ETH_DEF");
            break;
            // "WIFI_STA_DEF" "WIFI_AP_DEF" "ETH_DEF" "PPP_CLIENT" "PPP_SERVER"
    }
    for (int i = 0; i < 2; i++) {
        if ( is_empty_char(tp_struct->netif_texual[i]) ) {
            continue;
        }
        tp_struct->netif[i] = esp_netif_get_handle_from_ifkey(global_wifimode_struct.netif_texual[i]);
    }
}

static void upgrade_hostname() {
    wifi_mode_t current_wifi_mode;
    esp_err_t sethostname_err = 0;
    esp_err_t current_wifi_mode_retrieval = 0;
    current_wifi_mode_retrieval = esp_wifi_get_mode(&current_wifi_mode);
    customlog(current_wifi_mode_retrieval, 0, TAG_WIFI, "current_wifi_mode_retrieval: %s.", esp_err_to_name(current_wifi_mode_retrieval));
    if (current_wifi_mode_retrieval==ESP_OK) {
        wifimode_hash_table(current_wifi_mode, &global_wifimode_struct);
        char *found_nvs_hostname = HASHTABLE_FIND(hash_nvs_stores, "hostname");
        sethostname_err = esp_netif_set_hostname(global_wifimode_struct.netif[0], found_nvs_hostname);
        customlog(sethostname_err, 0, TAG_WIFI, "Hostname setup as %s: %s.", found_nvs_hostname, esp_err_to_name(sethostname_err));
        pin_hashtable_mqttout.j_hostname = found_nvs_hostname;
    }
}

static void wifi_init_softap(void) {
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t wifi_config = {
        .ap = {
            .ssid = EXAMPLE_ESP_AP_SSID,
            .ssid_len = strlen(EXAMPLE_ESP_AP_SSID),
            .password = "",
            .max_connection = EXAMPLE_ESP_MAX_STA_CONN,
            .authmode = WIFI_AUTH_WPA_WPA2_PSK
        },
    };

    if (strlen( (char)wifi_config.ap.password) == 0) {
        wifi_config.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(ESP_IF_WIFI_AP, &wifi_config));
    upgrade_hostname();
    ESP_ERROR_CHECK(esp_wifi_start());
    customlog(ESP_OK, 0, TAG_WIFI, "wifi_init_softap finished. SSID:%s password:%s", wifi_config.ap.ssid, wifi_config.ap.password);

}

static void wifi_init_sta(const char *ssid, const char *password) {
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = "",
            .password = "",
        },
    };
    strlcpy((char*) wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
    strlcpy((char*) wifi_config.sta.password, password, sizeof(wifi_config.sta.password));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(ESP_IF_WIFI_STA, &wifi_config));
    upgrade_hostname();
    ESP_ERROR_CHECK(esp_wifi_start());
    customlog(ESP_OK, 0, TAG_WIFI, "wifi_init_sta finished.");
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    esp_err_t esp_wifi_connect_result;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect_result = esp_wifi_connect();
        customlog(esp_wifi_connect_result, 0, TAG_WIFI, "wifi connection %s", esp_err_to_name(esp_wifi_connect_result));
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect_result = esp_wifi_connect();
        customlog(esp_wifi_connect_result, 0, TAG_WIFI, "Disconnected, trying to reconnect...wifi connection %s", esp_err_to_name(esp_wifi_connect_result));
        if (s_retry_num < EXAMPLE_ESP_MAXIMUM_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
            customlog(ESP_OK, 0, TAG_WIFI, "Try to reconnect to the AP.");
        } else {
            customlog(ESP_FAIL, 0, TAG_WIFI, "Exceeds max retries. Connection to the AP failed. Activate AP mode instead.");
            esp_wifi_disconnect();
            esp_wifi_stop();
            wifi_init_softap();
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        // upgrade_hostname();
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        sprintf(gotipptr, IPSTR, IP2STR(&event->ip_info.ip));
        customlog(ESP_OK, 0, TAG_WIFI, "Got IP: %s ", gotip);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void initialize_wifi(void);
static void initialize_wifi(void)
{
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &instance_got_ip));

    char *found_nvs_wifissid = HASHTABLE_FIND(hash_nvs_stores, "wifissid");
    if (is_empty_char(found_nvs_wifissid)) {
        customlog(ESP_OK, 0, TAG_WIFI, "Failed to read WiFi credentials from NVS. Initiate WIFI AP.");
        wifi_init_softap();
    } else {
        customlog(ESP_OK, 0, TAG_WIFI, "Found WiFi credentials in NVS");
        wifi_init_sta(
            found_nvs_wifissid,
            HASHTABLE_FIND(hash_nvs_stores, "wifipass")
        );
    }
}

static void print_chip_info(void)
{
    /* Print chip information */
    // esp_chip_info_t chip_info;
    // uint32_t flash_size;
    // esp_chip_info(&chip_info);
    // customlog(ESP_OK,
    //         0,
    //         TAG_SYSTEM,
    //         "This is %s chip with %d CPU core(s), %s%s%s%s, ",
    //         CONFIG_IDF_TARGET,
    //         chip_info.cores,
    //         (chip_info.features & CHIP_FEATURE_WIFI_BGN) ? "WiFi/" : "",
    //         (chip_info.features & CHIP_FEATURE_BT) ? "BT" : "",
    //         (chip_info.features & CHIP_FEATURE_BLE) ? "BLE" : "",
    //         (chip_info.features & CHIP_FEATURE_IEEE802154) ? ", 802.15.4 (Zigbee/Thread)" : "");

    // customlog(ESP_OK, 0, TAG_SYSTEM, "silicon revision v%d.%d, ", chip_info.revision / 100, chip_info.revision % 100);
    // esp_err_t get_flash_size_result = esp_flash_get_size(NULL, &flash_size);
    // customlog(ESP_OK, 0, TAG_SYSTEM, "Get flash size %s, %" PRIu32 "MB %s flash\n", esp_err_to_name(get_flash_size_result), flash_size / (uint32_t)(1024 * 1024),
    //        (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");
    customlog(ESP_OK,
            0, 
            TAG_SYSTEM,
            "Free heap size: %d bytes, Largest free block: %d bytes, Minimum free heap size: %d bytes",
            heap_caps_get_free_size(MALLOC_CAP_8BIT),
            heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
            heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
}

static void print_current_ip(void)
{
    wifi_mode_t current_wifi_mode;
    esp_err_t current_wifi_mode_retrieval = esp_wifi_get_mode(&current_wifi_mode);
    customlog(current_wifi_mode_retrieval, 0, TAG_WIFI, "WiFi mode retrieval: %s", esp_err_to_name(current_wifi_mode_retrieval));
    if (current_wifi_mode_retrieval==ESP_OK) {
        wifimode_hash_table(current_wifi_mode, &global_wifimode_struct);
        customlog(ESP_OK, 0, TAG_WIFI, "current wifi mode : %s ", global_wifimode_struct.texual_wifi_mode);
        esp_netif_ip_info_t ip_info;
        esp_err_t get_ip_info_result;
        for (int i = 0; i < 2; i++) {
            if ( is_empty_char(global_wifimode_struct.netif_texual[i]) ) {
                continue;
            }
            get_ip_info_result = esp_netif_get_ip_info(global_wifimode_struct.netif[i], &ip_info);
            customlog(get_ip_info_result, 0, TAG_WIFI, "netif_get_ipinfo on %s result: %s", global_wifimode_struct.netif_texual[i], esp_err_to_name(get_ip_info_result));
            if (get_ip_info_result==ESP_OK) {
                customlog(get_ip_info_result, 0, TAG_WIFI, "IP Address: " IPSTR ", Subnet mask: " IPSTR ", Gateway: " IPSTR, IP2STR(&ip_info.ip), IP2STR(&ip_info.netmask), IP2STR(&ip_info.gw));
            }
        }
    }
}


static esp_err_t ota_post_handler(httpd_req_t *req) {
    char buf[256];
    char *bufp = buf;
    char responseStr[64];
    char *responseStrptr = responseStr;
    uint32_t remaining = req->content_len;
    uint16_t received;
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "POST");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Referer, User-agent, Origin, Content-Type");
    if (req->method != HTTP_POST) {
        received = httpd_req_recv(req, bufp, MIN(req->content_len, sizeof(buf) ) );
        sprintf(responseStrptr,"NOT HTTP_POST, method %d, received %" PRIu16 , req->method, received);
        httpd_resp_sendstr(req, responseStr);
        customlog(ESP_OK, 0, TAG_HTTP, responseStr);
        memset(responseStrptr, '\0', sizeof(responseStr)*sizeof(char));
        return ESP_OK;
    } else {
        char qstring[32] = "";
        char *qstringptr = qstring;
        char fsize[24] = "";
        char *fsizeptr = fsize;
        httpd_req_get_url_query_str(req, qstringptr, sizeof(qstring));
        httpd_query_key_value(qstringptr, "fsize", fsizeptr, sizeof(fsize));
        // uint32_t fsize_int = atoi(fsize);

        // char *ptr1,*ptr2,*ptr3,*ptr4 = NULL;
        // char *buf_retrieval_startingpoint,*buf_retrieval_endingpoint = NULL;
        // char substring_to_copy[256];
        // char *substring_to_copyp = substring_to_copy;
        // onebit_t tobreak_flag = ONE_BIT_FIELD(0);
        // size_t tmp_str_length;
        uint32_t processed_chars = 0;
        uint32_t process_step = 0;

        esp_ota_handle_t ota_handle;
        const esp_partition_t *ota_partition = esp_ota_get_next_update_partition(NULL);
        esp_err_t esp_ota_begin_res = esp_ota_begin(ota_partition, OTA_SIZE_UNKNOWN, &ota_handle);
        customlog(esp_ota_begin_res, 1, TAG_OTA, "OTA begin: %s", esp_err_to_name(esp_ota_begin_res));
        if (esp_ota_begin_res != ESP_OK) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA begin failed");
            return ESP_FAIL;
        }
        esp_err_t esp_ota_write_result;
        while ( (remaining > 0) ) { // tobreak_flag.bit!=1 && && (processed_chars < fsize_int) 
            received = httpd_req_recv(req, bufp, MIN(remaining, sizeof(buf)));
            customlog(ESP_OK, 0, TAG_HTTP,
                    "HTTP_POST, method %d, step %" PRIu32 " received %" PRIu16 " processed_chars %" PRIu32 " remaining %" PRIu32,
                    req->method, process_step++, received, processed_chars, remaining);
            // ESP_LOG_BUFFER_HEXDUMP(TAG_HTTP, bufp, MIN(remaining, sizeof(buf)), ESP_LOG_WARN);
            // ptr1 = strstr(bufp, "Content-Disposition:");
            // ptr2 = strstr(bufp, "Content-Type:");
            // tmp_str_length = strlen(bufp);
            // if (ptr1==NULL && ptr2==NULL) {
            //     buf_retrieval_startingpoint = bufp;
            // } else {
            //     buf_retrieval_startingpoint = (ptr1 > ptr2 && ptr1!=NULL) ? ptr1 : ptr2;
            //     buf_retrieval_startingpoint = strchr(buf_retrieval_startingpoint, '\r\n\r\n');
            //     buf_retrieval_startingpoint = trim(buf_retrieval_startingpoint,0,0);
            // }
            // ptr3 = strstr(buf_retrieval_startingpoint, "-----my_custom_ota_boundary-----");
            // qstringp = trim(qstringp,1,0);
            // ptr4 = (is_empty_char(qstringp)) ? NULL : strstr(buf_retrieval_startingpoint, qstringp);
            // if (ptr3==NULL && ptr4==NULL) {
            //     buf_retrieval_endingpoint = bufp + tmp_str_length - 1;
            //     tobreak_flag.bit = 0;
            // } else if ( (ptr3!=NULL && ptr4==NULL) || (ptr3==NULL && ptr4!=NULL) ) {
            //     buf_retrieval_endingpoint = (ptr3==NULL) ? ptr4 : ( (ptr3<=buf_retrieval_startingpoint) ? bufp + tmp_str_length - 1 : trim(ptr3,0,1) );
            //     tobreak_flag.bit = (ptr3!=NULL && ptr3>buf_retrieval_startingpoint) ? 1 : 0;
            // } else {
            //     buf_retrieval_endingpoint = (ptr3<ptr4 && ptr3>=buf_retrieval_startingpoint ) ? trim(ptr3,0,1) : ptr4;
            //     tobreak_flag.bit = (ptr3>=buf_retrieval_startingpoint) ? 1 : 0;
            // }
            // get_substring(buf_retrieval_startingpoint, buf_retrieval_endingpoint, substring_to_copyp);
            // processed_chars += strlen(substring_to_copyp);

            // customlog(ESP_OK, TAG_HTTP, "HTTP_POST method %d step %" PRIu32 " received %" PRIu16 " processed_chars %" PRIu32 " fsize_int %" PRIu32 ", qstring %s with substring_to_copy:", req->method, process_step++, received, processed_chars, fsize_int, qstring);
            // if (strlen(substring_to_copyp)==0) {
            //     customlog(ESP_OK, TAG_HTTP,"buf_stpoint is %p, buf_endpoint is %p, ptr3 is %p, ptr4 is %p, bufp(len 0) is %s", (void*)buf_retrieval_startingpoint, (void*)buf_retrieval_endingpoint, (void*)ptr3, (void*)ptr4, bufp);
            // }

            if (received <= 0) {
                esp_ota_end(ota_handle);
                customlog(ESP_FAIL, 0, TAG_OTA, "OTA receive failed");
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA receive failed");
                return ESP_FAIL;
            }

            esp_ota_write_result = esp_ota_write(ota_handle, bufp, MIN(remaining, sizeof(buf)) );
            customlog(esp_ota_write_result, 0, TAG_OTA, "esp_ota_write result: %s", esp_err_to_name(esp_ota_write_result));
            if (esp_ota_write_result != ESP_OK) {
                esp_ota_end(ota_handle);
                customlog(ESP_FAIL, 0, TAG_OTA, "bufp %s", bufp);
                ESP_LOG_BUFFER_HEXDUMP(TAG_OTA, bufp, MIN(remaining, sizeof(buf)), ESP_LOG_WARN);
                // customlog(ESP_FAIL, TAG_OTA, "substring_to_copyp is %s", substring_to_copyp);
                // ESP_LOG_BUFFER_HEXDUMP(TAG_OTA, substring_to_copyp, strlen(substring_to_copyp), ESP_LOG_WARN);
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA write failed");
                return ESP_FAIL;
            }

            remaining -= received;
            memset(buf, '\0', sizeof(buf));
            processed_chars += received;
            // memset(substring_to_copy, '\0', sizeof(substring_to_copy));
        }

        esp_err_t esp_ota_end_result[2] = {esp_ota_end(ota_handle), esp_ota_set_boot_partition(ota_partition)};
        char otaend_explanation[36];
        for (uint i=0; i<sizeof(esp_ota_end_result);i++) {
            strcpy(otaend_explanation, (i==0) ? "esp_ota_end" : "esp_ota_set_boot_partition");
            customlog(esp_ota_end_result[i], 0, TAG_OTA, "%s result: %s", otaend_explanation, esp_ota_end_result[i]);
            if (esp_ota_end_result[i] != ESP_OK) {
                strcat(otaend_explanation," failed");
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, otaend_explanation);
                return ESP_FAIL;
            }
        }

        customlog(ESP_OK, 0, TAG_OTA, "Firmware update complete. Rebooting...");
        httpd_resp_sendstr(req, responseStr);
        vTaskDelay(pdMS_TO_TICKS(10000));
        esp_restart();
        return ESP_OK;
    }

}

esp_err_t trigger_factory_reset() {
    esp_partition_subtype_t partitiontypes[3] = {ESP_PARTITION_SUBTYPE_APP_OTA_0, ESP_PARTITION_SUBTYPE_APP_OTA_1, ESP_PARTITION_SUBTYPE_APP_FACTORY};
    const esp_partition_t *partition_temp = NULL;
    esp_err_t err = ESP_OK;
    char *if_fac = "(factory)";
    for (uint8_t i = 0; i < sizeof(partitiontypes)/sizeof(partitiontypes[0]); i++) {
        partition_temp = esp_partition_find_first(ESP_PARTITION_TYPE_APP, partitiontypes[i], NULL);
        if (partition_temp != NULL && i<2) {
            if (i==2) {
                err = esp_ota_set_boot_partition(partition_temp);
                customlog(err, 1, TAG_SYSTEM, "set factory partition as boot partition: %s", esp_err_to_name(err));
            } else {
                err = esp_partition_erase_range(partition_temp, 0, partition_temp->size);
                customlog(err, 1, TAG_SYSTEM, "erase OTA_%d partition result: %s", i, esp_err_to_name(err));
            }
        } else {
            customlog(ESP_FAIL, 1, TAG_SYSTEM, "partition%d%s not found", i, (i==3) ? if_fac : "");
        }
    }
    return err;
}

static esp_err_t index_get_handler(httpd_req_t *req)
{
    // httpd_resp_send_chunk(req, HTML_FORM_part1, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, gotipptr, HTTPD_RESP_USE_STRLEN);
    // httpd_resp_send_chunk(req, HTML_FORM_part2, HTTPD_RESP_USE_STRLEN);
    // httpd_resp_send_chunk(req, gotipptr, HTTPD_RESP_USE_STRLEN);
    // httpd_resp_send_chunk(req, HTML_FORM_part3, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t configure_post_handler(httpd_req_t *req) {

    // Save WiFi credentials to NVS
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    customlog(err, 1, TAG_NVS, "nvs_flash_init: %s", esp_err_to_name(err));
    err = nvs_open("storage", NVS_READWRITE, &nvs_handle);
    nvs_close(nvs_handle);
    err = nvs_open("storage", NVS_READWRITE, &nvs_handle);
    customlog(err, 1, TAG_NVS, "opening NVS handle: %s", esp_err_to_name(err));
    if (err != ESP_OK) {
        return ESP_FAIL;
    }
    size_t bufsize = 104;
    char buf[bufsize];
    char *bufptr = buf;

    char *and_signptr;
    char *equal_signptr;
    char temp_cross_iter[NVS_STORAGE_VALUE_SIZE];
    char *temp_cross_iter_ptr = temp_cross_iter;
    memset(temp_cross_iter_ptr, '\0', sizeof(temp_cross_iter)*sizeof(char));
    char *check_broken_flag_ptr, *boundary_ptr;
    char assign_value[NVS_STORAGE_VALUE_SIZE];
    char *assign_value_ptr=assign_value;
    char previous_assign_value[NVS_STORAGE_VALUE_SIZE];
    char *previous_assign_value_ptr=previous_assign_value;
    char completed_assign_value[NVS_STORAGE_VALUE_SIZE];
    char *completed_assign_value_ptr = completed_assign_value;
    char decoded_assign_value[NVS_STORAGE_VALUE_SIZE];
    char *decoded_completed_assign_value = completed_assign_value;
    char *decoded_assign_value_ptr = decoded_assign_value;
    // char *decoded_url = url_decode(encoded_url);
    onebit_t completiontype_flag = ONE_BIT_FIELD(0);
    onebit_t broken_flag = ONE_BIT_FIELD(0);
    onebit_t nextround_process_broken_flag = ONE_BIT_FIELD(0);
    onebit_t reboot_flag = ONE_BIT_FIELD(0);
    uint16_t remaining = req->content_len;
    uint16_t reqrecvret;
    const char *format_checkstr = "toformatto";
    const char *factoryreset_checkstr = "factoryreset";
    uint8_t is_last_segment;
    while (remaining > 0) {
        broken_flag.bit = 0; //reset when switches between segments
        if ((reqrecvret = httpd_req_recv(req, bufptr, MIN(remaining, bufsize-1))) <= 0) {
            if (reqrecvret*(-1) == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            return ESP_FAIL;
        }
        if (buf!=bufptr) {
            strcpy(buf, bufptr);
            bufptr = buf;
        }
        bufptr[bufsize-1] = '\0';

        customlog(ESP_OK, 0, TAG_HTTP, "outer loop START: bufptr %s", bufptr);

        // factory reset
        onebit_t format_flag = ONE_BIT_FIELD(strstr(bufptr, format_checkstr) != NULL);
        if (format_flag.bit) {
            err = trigger_factory_reset();
            if (err == ESP_OK) {
                reboot_flag.bit = 1;
            }
        }

        // format
        onebit_t factoryreset_flag = ONE_BIT_FIELD(strstr(bufptr, factoryreset_checkstr) != NULL);
        if (factoryreset_flag.bit) {
            err = nvs_flash_erase();
            if (err == ESP_OK) {
                reboot_flag.bit = 1;
            }
            customlog(err, 1, TAG_NVS, "NVS formatting: %s", esp_err_to_name(err));
        }

        while (!is_empty_char(bufptr) && (broken_flag.bit!=1) && !format_flag.bit && !factoryreset_flag.bit) {
            is_last_segment = (remaining<=bufsize);
            // printf(" inner loop START0: bufptr %s\n", bufptr);
            equal_signptr = strchr(bufptr,'=');
            and_signptr = strchr(bufptr,'&');
            check_broken_flag_ptr = (completiontype_flag.bit==0) ? equal_signptr : and_signptr;
            boundary_ptr = check_broken_flag_ptr; //(completiontype_flag.bit==0) ? equal_signptr : and_signptr;
            strcpy(previous_assign_value_ptr, assign_value_ptr);
            broken_flag.bit = (check_broken_flag_ptr==NULL) ? 1 : 0;
            if (nextround_process_broken_flag.bit==1) { //happens when previous round is broken at end like JDoutput
                // printf("  situation 0\n");
                get_substring(bufptr, boundary_ptr, assign_value_ptr, 0);
                // assign_value[NVS_STORAGE_VALUE_SIZE - 1] = '\0';
                strcat(temp_cross_iter_ptr, assign_value_ptr);
                strcpy(assign_value_ptr, temp_cross_iter_ptr);
                memset(temp_cross_iter_ptr, '\0', NVS_STORAGE_VALUE_SIZE);
                if (completiontype_flag.bit==0 && broken_flag.bit==0) {
                    strcpy(completed_assign_value, assign_value_ptr);
                }
                if (broken_flag.bit==1) {
                    strcpy(temp_cross_iter_ptr, assign_value_ptr);
                }
                nextround_process_broken_flag.bit = (broken_flag.bit==1) ? 1 : 0;
            } else if (broken_flag.bit==1) { //happens when previous round like mqttpubtopic=JDoutput at start0
                // printf("  situation 1\n");
                strcpy(temp_cross_iter_ptr, bufptr);
                // assign_value_ptr = bufptr; //to be reviewed
                strcpy(assign_value_ptr, bufptr); //to be reviewed
                nextround_process_broken_flag.bit = 1;
            } else {
                // printf("  situation 2\n");
                get_substring(bufptr, boundary_ptr, assign_value_ptr, 0);
                // printf("    assign_value_ptr is %s\n", assign_value_ptr);
                if (completiontype_flag.bit==0) {
                    strncpy(completed_assign_value, assign_value_ptr, NVS_STORAGE_VALUE_SIZE );
                }
                // printf("inner loop START0.5: bufptr %s", bufptr);
                nextround_process_broken_flag.bit = 0;
            }
            // printf("    inner loop START1: bufptr %s\n", bufptr);

            //yielding
            if (
                ((completiontype_flag.bit==1 && broken_flag.bit==0) || ( broken_flag.bit==1 && is_last_segment )) 
                && (!is_empty_char(assign_value_ptr))
            ) {
                // printf("      yielding %s %s\n", completed_assign_value, assign_value_ptr);
                decoded_completed_assign_value = url_decode(completed_assign_value);
                decoded_assign_value_ptr = url_decode(assign_value_ptr);
                err = nvs_set_str(nvs_handle, decoded_completed_assign_value, decoded_assign_value_ptr);
                customlog(err, 0, TAG_NVS, "    setting %s in NVS as %s: %s", decoded_completed_assign_value, decoded_assign_value_ptr, esp_err_to_name(err));
                reboot_flag.bit = (strstr(decoded_completed_assign_value, "wifi")!=NULL) ? 1 : reboot_flag.bit;
                free(decoded_completed_assign_value);
                free(decoded_assign_value_ptr);
                if (err != ESP_OK) {
                    nvs_close(nvs_handle);
                    return ESP_FAIL;
                }
            }

            // printf("processed: bufptr %s", bufptr);
            // bufptr = is_empty_char(boundary_ptr) ? bufptr : boundary_ptr+1;
            // printf("    inner loop END0 bufptr %s, temp_cross_iter_ptr %s\n", bufptr, temp_cross_iter_ptr);
            completiontype_flag.bit = (broken_flag.bit==1) ? completiontype_flag.bit : (completiontype_flag.bit==0 ? 1 : 0);
            // printf("    completiontype_flag.bit complete\n");
            if (!is_empty_char(boundary_ptr)) {
                // bufptr = ;
                strcpy(buf, boundary_ptr+1);
                bufptr = buf;
            } // else if (is_empty_char(bufptr) || (strlen(bufptr)<=NVS_STORAGE_VALUE_SIZE && broken_flag.bit==1) || (remaining<=NVS_STORAGE_VALUE_SIZE && broken_flag.bit==1)) {
            //     strcpy(temp_cross_iter_ptr, bufptr);
            //     break;
            // }
            // printf(" inner loop END1 bufptr %s\n\n\n", bufptr);
        }
        remaining -= reqrecvret;
        // customlog(ESP_OK, 0, TAG_HTTP, "outer loop END: bufptr %s", bufptr);
    }

    // bufptr[req->content_len] = '\0';
    customlog(ESP_OK, 0, TAG_HTTP, "post update all done 0.");
    nvs_commit(nvs_handle);
    nvs_close(nvs_handle);
    httpd_resp_send_chunk(req, completeReqResponse, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(6000));
    if (reboot_flag.bit==1) {
        // Reconnect to the new WiFi implement reconnect logic
        esp_restart();
    }
    return ESP_OK;
}



/*
typedef struct {
    httpd_handle_t hd;
    int fd;
} ws_async_context_t;


static void ws_async_send(void *arg)
{
    ws_async_context_t *context = (ws_async_context_t *) arg;
    httpd_ws_frame_t ws_pkt;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
    ws_pkt.payload = (uint8_t*) malloc(1024);
    ws_pkt.len = 1024;
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    while (1) {
        vTaskDelay(1000 / portTICK_PERIOD_MS);

        int current;
        int amblight;
        int gas1;
        int gas2;

        ESP_ERROR_CHECK(adc_oneshot_read(adc_handle, ADC_CHANNEL_0, &current));
        ESP_ERROR_CHECK(adc_oneshot_read(adc_handle, ADC_CHANNEL_3, &amblight));
        ESP_ERROR_CHECK(adc_oneshot_read(adc_handle, ADC_CHANNEL_6, &gas1));
        ESP_ERROR_CHECK(adc_oneshot_read(adc_handle, ADC_CHANNEL_7, &gas2));

        int ext_temp = ds18b20_get_temp(); // Assuming you have a DS18B20 library
        int humanpresence = gpio_get_level(GPIO_NUM_14);

        cJSON *json = cJSON_CreateObject();
        cJSON_AddNumberToObject(json, "current", current);
        cJSON_AddNumberToObject(json, "amblight", amblight);
        cJSON_AddNumberToObject(json, "ext_temp", ext_temp);
        cJSON_AddNumberToObject(json, "humanpresence", humanpresence);
        cJSON_AddNumberToObject(json, "gas1", gas1);
        cJSON_AddNumberToObject(json, "gas2", gas2);

        char *json_str = cJSON_PrintUnformatted(json);
        ws_pkt.len = strlen(json_str);
        memcpy(ws_pkt.payload, json_str, ws_pkt.len);

        esp_err_t ret = httpd_ws_send_frame_async(context->hd, context->fd, &ws_pkt);
        customlog(ret, 0, TAG_WS, "sending WebSocket frame: %s", esp_err_to_name(ret));
        if (ret != ESP_OK) {
            break;
        }

        cJSON_Delete(json);
        free(json_str);
    }

    free(ws_pkt.payload);
    free(context);
    vTaskDelete(NULL);
}

httpd_ws_type_t my_httpd_ws_get_frame_type(httpd_req_t *req)
{
    uint8_t buf[2];
    if (httpd_req_recv(req, (char *)buf, 2) != 2) {
        return HTTPD_WS_TYPE_CONTINUE; // Default to continuation if we can't read the header
    }

    uint8_t opcode = buf[0] & 0x0F;
    return (httpd_ws_type_t) opcode;
}


static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        httpd_ws_frame_t ws_pkt;
        memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
        ws_pkt.type = my_httpd_ws_get_frame_type(req);
        ws_pkt.payload = NULL;
        ws_pkt.len = 0;
        
        // Get the frame length
        esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
        customlog(ret, 0, TAG_WS, "get frame length: %s", esp_err_to_name(ret));
        if (ret != ESP_OK) {
            return ret;
        }

        // Allocate memory for the frame payload
        ws_pkt.payload = (uint8_t*) malloc(ws_pkt.len + 1);
        if (ws_pkt.payload == NULL) {
            customlog(ESP_FAIL, 0, TAG_WS, "Failed to allocate memory for frame payload");
            return ESP_ERR_NO_MEM;
        }

        // Receive the actual frame
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
        customlog(ret, 0, TAG_WS, "receive frame: %s", esp_err_to_name(ret));
        if (ret != ESP_OK) {
            free(ws_pkt.payload);
            return ret;
        }
        ws_pkt.payload[ws_pkt.len] = '\0'; // Null-terminate the received payload

        customlog(ESP_OK, 0, TAG_WS, "Received message: %s", ws_pkt.payload);

        if (strcmp((char *)ws_pkt.payload, "get_data") == 0) {
            ws_async_context_t *context = (ws_async_context_t *) malloc(sizeof(ws_async_context_t));
            context->hd = req->handle;
            context->fd = httpd_req_to_sockfd(req);
            xTaskCreate(ws_async_send, "ws_async_send", 4096, context, 10, NULL);
        }

        free(ws_pkt.payload);
        return ESP_OK;
    }
    return ESP_FAIL;
}
*/

static httpd_handle_t start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL;
    esp_err_t ret0, ret;
    // static httpd_uri_hashtable_t uri_ws = {
    //     .uri = "/ws",
    //     .method = HTTP_GET,
    //     .handler = ws_handler,
    //     .user_ctx = NULL
    // };
    ret0 = httpd_start(&server, &config);
    customlog(ret0, 1, TAG_HTTP, "httpd_start: %s", esp_err_to_name(ret0));
    if (ret0 == ESP_OK) {
        httpd_uri_t uri_handlers[] = {
            {
                .uri = "/ota",
                .method = HTTP_POST,
                .handler = ota_post_handler,
                .user_ctx = NULL
            },
            {
                .uri = "/ota",
                .method = HTTP_OPTIONS,
                .handler = ota_post_handler,
                .user_ctx = NULL
            },
            {
                .uri = "/",
                .method = HTTP_GET,
                .handler = index_get_handler,
                .user_ctx = NULL
            },
            {
                .uri = "/configure",
                .method = HTTP_POST,
                .handler = configure_post_handler,
                .user_ctx = NULL
            }
        };
        for (int i = 0; i < sizeof(uri_handlers) / sizeof(uri_handlers[0]); i++) {
            // Register each URI handler
            ret = httpd_register_uri_handler(server, &uri_handlers[i]);
            // Log the registration result
            customlog(ret, 1, TAG_HTTP, "HTTPD registered URI: %s, Method: %d, Result: %s", 
                    uri_handlers[i].uri, 
                    uri_handlers[i].method, 
                    esp_err_to_name(ret));
        }
    }
    return server;
}


// static void stop_webserver(httpd_handle_t server) {
//     if (server) {
//         httpd_stop(server);
//     }
// }


static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;
    char receivedmqqdata[100] = "";
    char receivedmqqtopic[50] = "";
    switch (event->event_id) {
        case MQTT_EVENT_CONNECTED:
            customlog(ESP_OK, 0, TAG_MQTT, "MQTT connected!");
            esp_mqtt_client_subscribe(mqtt_client, HASHTABLE_FIND(hash_nvs_stores, "mqttsubtopic"), 0);
            break;
        case MQTT_EVENT_SUBSCRIBED:
            customlog(ESP_OK, 0, TAG_MQTT, "MQTT subscribed!");
            break;
        case MQTT_EVENT_DATA:
            customlog(ESP_OK, 0, TAG_MQTT, "NEW MQTT data arrives!");
            strncpy(receivedmqqdata, event->data, MIN(event->data_len, sizeof(receivedmqqdata) ));
            strncpy(receivedmqqtopic, event->topic, MIN(event->topic_len, sizeof(receivedmqqtopic) ));
            if (strcmp(receivedmqqtopic, HASHTABLE_FIND(hash_nvs_stores, "mqttsubtopic")) == 0) {
                customlog(ESP_OK, 0, TAG_MQTT, "receivedmqqdata %s", receivedmqqdata);
                cJSON *json = cJSON_Parse(receivedmqqdata);
                if (json == NULL) {
                    cJSON_Delete(json);
                    break;
                } else {
                    cJSON *current_element = NULL;
                    cJSON_ArrayForEach(current_element, json) {
                        customlog(ESP_OK, 0, TAG_MQTT, "  key: %s, Type: %d", current_element->string, current_element->type);
                        if (current_element->type == cJSON_Number) {
                            customlog(ESP_OK, 0, TAG_MQTT, "  Value (double): %f", current_element->valuedouble);
                            customlog(ESP_OK, 0, TAG_MQTT, "  Value (int): %d\n", current_element->valueint);
                        } else if (current_element->type == cJSON_String) {
                            customlog(ESP_OK, 0, TAG_MQTT, "  Value (string): %s\n", current_element->valuestring);
                        }
                        if (strcmp(current_element->string, "rly1ctrl")==0) {
                            customlog(ESP_OK, 0, TAG_GPIO, "trigger rly1ctrl as %d", current_element->valueint);
                            pin_hashtable_mqttout.p_o_rly1switch = current_element->valueint;
                        }
                        if (strcmp(current_element->string, "rly2ctrl")==0) {
                            customlog(ESP_OK, 0, TAG_GPIO, "trigger rly2ctrl as %d", current_element->valueint);
                            pin_hashtable_mqttout.p_o_rly2switch = current_element->valueint;
                        }
                        if (strcmp(current_element->string, "humanpresencectrl")==0) {
                            customlog(ESP_OK, 0, TAG_GPIO, "trigger humanpresencectrl as %d", current_element->valueint);
                            pin_hashtable_mqttout.p_o_humanpresenceswitch = current_element->valueint;
                        }
                        if (strcmp(current_element->string, "ch4ctrl")==0) {
                            customlog(ESP_OK, 0, TAG_GPIO, "trigger ch4ctrl as %d", current_element->valueint);
                            pin_hashtable_mqttout.p_o_ch4switch = current_element->valueint;
                        }
                        if (strcmp(current_element->string, "coctrl")==0) {
                            customlog(ESP_OK, 0, TAG_GPIO, "trigger coctrl as %d", current_element->valueint);
                            pin_hashtable_mqttout.p_o_coswitch = current_element->valueint;
                        }
                    }
                    cJSON_Delete(current_element);
                    // cJSON_free(json);
                    cJSON_Delete(json);
                }
            }

            break;
        default:
            break;
    }
}

static void mqtt_app_start(void)
{
    char *mqttsvraddr = HASHTABLE_FIND(hash_nvs_stores, "mqttsvraddr");
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = mqttsvraddr,
    };

    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_err_t mqtt_initialize_status = (mqtt_client==NULL) ? ESP_FAIL : ESP_OK;
    customlog(mqtt_initialize_status, 0, TAG_MQTT, "MQTT client initiation with addr %s: %s", mqttsvraddr, esp_err_to_name(mqtt_initialize_status) );
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, mqtt_client);
    esp_mqtt_client_start(mqtt_client);
}

static void initialize_ntp(void)
{
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, HASHTABLE_FIND(hash_nvs_stores, "ntpsvraddr"));
    esp_sntp_init();
}

// ADC Configuration
static adc_oneshot_unit_handle_t oneshot_adc_handle;
static void configure_oneshot_adc()
{
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = ADC_UNIT_1,
        .clk_src = ADC_RTC_CLK_SRC_DEFAULT, //ADC_RTC_CLK_SRC,
    };
    esp_err_t err = adc_oneshot_new_unit(&init_config, &oneshot_adc_handle);
    customlog(err, 1, TAG_GPIO, "adc_oneshot_new_unit: ", esp_err_to_name(err));

    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,// SOC_ADC_DIGI_MAX_BITWIDTH
        .atten = ADC_ATTEN_DB_12,
    };

    adc_channel_t adcchannels[] = {ADC_CHANNEL_0,ADC_CHANNEL_3,ADC_CHANNEL_6,ADC_CHANNEL_7};  // GPIO36,39,34,35
    for (uint8_t i=0;i<sizeof(adcchannels)/sizeof(adcchannels[0]);i++) {
        err = adc_oneshot_config_channel(oneshot_adc_handle, adcchannels[i], &config);
        customlog(err, 1, TAG_GPIO, "adc_oneshot_config_channel %d: %s", adcchannels[i], esp_err_to_name(err));
    }
}

static void gpio_init(void)
{
    esp_err_t err;
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL<<GPIO_NUM_32) | (1ULL<<GPIO_NUM_33) | (1ULL<<GPIO_NUM_2) | (1ULL<<GPIO_NUM_4) | (1ULL<<GPIO_NUM_15),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&io_conf);
    customlog(err, 0, TAG_GPIO, "configure GPIO output pins: %s", esp_err_to_name(err));

    gpio_num_t low_output_pins[] = {GPIO_NUM_32, GPIO_NUM_33, GPIO_NUM_2, GPIO_NUM_4, GPIO_NUM_15};
    for (uint8_t i = 0;i<sizeof(low_output_pins) / sizeof(low_output_pins[0]);i++) {
        err = gpio_set_level(low_output_pins[i], 0);
        customlog(err, 0, TAG_GPIO, "set GPIO output pin %ld low: %s", low_output_pins[i], esp_err_to_name(err));
    }

    io_conf.pin_bit_mask = (1ULL<<GPIO_NUM_13) | (1ULL<<GPIO_NUM_36) | (1ULL<<GPIO_NUM_39) | (1ULL<<GPIO_NUM_14) | (1ULL<<GPIO_NUM_34) | (1ULL<<GPIO_NUM_35);
    io_conf.mode = GPIO_MODE_INPUT;
    err = gpio_config(&io_conf);
    customlog(err, 0, TAG_GPIO, "configure GPIO input pins with pull-down: %s", esp_err_to_name(err));

    // io_conf.pin_bit_mask = (1ULL<<GPIO_NUM_13);
    // io_conf.pull_up_en = GPIO_PULLUP_ENABLE;
    // io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    // err = gpio_config(&io_conf);
    // customlog(err, 0, TAG_GPIO, "configure GPIO input pins with pull-up: %s", esp_err_to_name(err));
}

#define create_json_from_struct(X) _Generic((X), default: create_json_from_struct_mqttoutput, \
                          pin_hashtable_out_t: create_json_from_struct_mqttoutput)(X)

cJSON * create_json_from_struct_mqttoutput(pin_hashtable_out_t targettable) {
    cJSON *json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "current", targettable.p_i_current);
    cJSON_AddNumberToObject(json, "amblight", targettable.p_i_amblight);
    cJSON_AddNumberToObject(json, "ext_temp", targettable.p_i_ext_temp);
    cJSON_AddNumberToObject(json, "humanpresence", targettable.p_i_humanpresence);
    cJSON_AddNumberToObject(json, "ch4", targettable.p_i_ch4);
    cJSON_AddNumberToObject(json, "co", targettable.p_i_co);
    cJSON_AddNumberToObject(json, "rly1switch", targettable.p_o_rly1switch);
    cJSON_AddNumberToObject(json, "rly2switch", targettable.p_o_rly2switch);
    cJSON_AddNumberToObject(json, "ch4switch", targettable.p_o_ch4switch);
    cJSON_AddNumberToObject(json, "coswitch", targettable.p_o_coswitch);
    cJSON_AddNumberToObject(json, "humanpresenceswitch", targettable.p_o_humanpresenceswitch);
    cJSON_AddStringToObject(json, "gotip", targettable.j_gotip);
    cJSON_AddStringToObject(json, "hostname", targettable.j_hostname);
    return json;
}

// typedef struct ds18b20s_handles_type {
//     ds18b20_device_handle_t ds18b20s_handle[1];
//     unsigned int ds18b20_device_num : 3;
// } ds18b20s_handles_t;
// ds18b20s_handles_t ds18b20s_handles = {
//     .ds18b20s_handle = detected_handle,
//     .ds18b20_device_num = 0
// };
ds18b20_device_handle_t initialize_one_wire()
{
    // install 1-wire bus
    onewire_bus_handle_t bus = NULL;
    onewire_bus_config_t bus_config = {
        .bus_gpio_num = GPIO_NUM_13,
    };
    onewire_bus_rmt_config_t rmt_config = {
        .max_rx_bytes = 10, // 1byte ROM command + 8byte ROM number + 1byte device command
    };
    ESP_ERROR_CHECK(onewire_new_bus_rmt(&bus_config, &rmt_config, &bus));

    onewire_device_iter_handle_t iter = NULL;
    onewire_device_t next_onewire_device;
    esp_err_t search_result = ESP_OK;

    // create 1-wire device iterator, which is used for device search
    ESP_ERROR_CHECK(onewire_new_device_iter(bus, &iter));
    ESP_LOGI(TAG_GPIO, "Device iterator created, start searching...");
    esp_err_t find_ds18b20_new_device;
    ds18b20_device_handle_t detected_handle; //only one device
    uint8_t n_detected_onewire_devices = 0;
    do {
        search_result = onewire_device_iter_get_next(iter, &next_onewire_device);
        if (search_result == ESP_OK) { // found a new device, let's check if we can upgrade it to a DS18B20
            ds18b20_config_t ds_cfg = {};
            // check if the device is a DS18B20, if so, return the ds18b20 handle
            find_ds18b20_new_device = ds18b20_new_device(&next_onewire_device, &ds_cfg, &detected_handle);
            customlog(find_ds18b20_new_device,
                    0,
                    TAG_GPIO,
                    (find_ds18b20_new_device)==ESP_OK ?  "Found a DS18B20[%d], address: %016llX" : "Found an unknown device%d, address: %016llX",
                    (find_ds18b20_new_device)==ESP_OK ?  n_detected_onewire_devices++ : n_detected_onewire_devices,
                    next_onewire_device.address
                    );
        }
    } while (search_result != ESP_ERR_NOT_FOUND);
    ESP_ERROR_CHECK(onewire_del_device_iter(iter));
    customlog(ESP_OK, 0, TAG_GPIO, "Searching done, %d DS18B20 device(s) found", n_detected_onewire_devices);
    return detected_handle;
}

void set_pins_level(pin_hashtable_out_t targettable) {
    gpio_set_level(GPIO_NUM_32, targettable.p_o_rly1switch);
    gpio_set_level(GPIO_NUM_33, targettable.p_o_rly2switch);
    gpio_set_level(GPIO_NUM_15, targettable.p_o_humanpresenceswitch);
    gpio_set_level(GPIO_NUM_2, targettable.p_o_ch4switch); //2.2k ohm for 150mA MQ-4
    gpio_set_level(GPIO_NUM_4, targettable.p_o_coswitch); //4.3k ohm for 75mA MQ-7
}

#define ADC_CONTINUOUS_READ_LEN 379

esp_err_t continuous_adc_read(pin_hashtable_out_t *targettable) //IRAM_ATTR adc_continuous_handle_t 
{
    // "ADC" "continuous" "ESP32" "ESP-IDF" site:www.esp32.com
    // adc_oneshot_unit_handle_t adc_handle, 
    // ESP_ERROR_CHECK(adc_oneshot_read(oneshot_adc_handle, ADC_CHANNEL_0, &targettable.p_i_current));

    uint16_t current[ADC_CONTINUOUS_READ_LEN] = {0};
    uint8_t time_diffs[ADC_CONTINUOUS_READ_LEN] = {0};
    uint8_t i = 0;
    int64_t timeB = 0;
    int64_t timeC = 0;
    int64_t timeA = esp_timer_get_time();
    int tempcurrent = 0;
    for (i = 0; i < ADC_CONTINUOUS_READ_LEN; i++) {
        timeB = esp_timer_get_time();
        adc_oneshot_read(oneshot_adc_handle, ADC_CHANNEL_0, &tempcurrent);
        current[i] = (uint16_t)tempcurrent;
        timeC = esp_timer_get_time();
        time_diffs[i] = (uint8_t)(timeC - timeB); //requires about 44ms
    }
    // Print the results and Calculate the mean of the readings
    uint16_t total_time = (uint16_t)(timeC - timeA);
    uint32_t sum_current = 0;
    uint32_t sum_timediff = 0;
    uint16_t max_current = 0;
    uint8_t max_current_i = 0;
    uint16_t min_current = 4096;
    uint8_t min_current_i = 0;
    for (i = 0; i < ADC_CONTINUOUS_READ_LEN; i++) {
        sum_current += current[i];
        sum_timediff += time_diffs[i];
        if (current[i]<min_current) {
            min_current = current[i];
            min_current_i = i;
        }
        if (current[i]>max_current) {
            max_current = current[i];
            max_current_i = i;
        }
        customlog(ESP_OK, 0, TAG_GPIO, "current[%d] = %hu, time_diff[%d] = %d ms", i, current[i], i, time_diffs[i]);
    }
    uint16_t meancurrent = sum_current / ADC_CONTINUOUS_READ_LEN;
    uint8_t meantimediff = sum_timediff / ADC_CONTINUOUS_READ_LEN;
    customlog(ESP_OK, 0, TAG_GPIO,
        "mean current %" PRIu16", max current %" PRIu16 ", min current %" PRIu16 " mean timediff %" PRIu8 ", total time %" PRIu16,
        meancurrent, max_current, min_current, meantimediff, total_time);
    targettable->p_i_current = meancurrent;
    // esp_err_t ret;
    // uint32_t ret_num = 0;
    // uint8_t bufresult[ADC_CONTINUOUS_READ_LEN] = {0};
    // uint8_t *bufresult_ptr = bufresult;
    // memset(bufresult_ptr, 0xcc, ADC_CONTINUOUS_READ_LEN*sizeof(uint8_t)); //
    // ret = adc_continuous_read(adc_handle, bufresult_ptr, ADC_CONTINUOUS_READ_LEN, &ret_num, ADC_MAX_DELAY); //portMAX_DELAY
    // customlog(ret, 0, TAG_GPIO, "continuous ADC gets %"PRIu32" results while max %"PRIu16, ret_num, ADC_CONTINUOUS_READ_LEN*sizeof(uint8_t));
    // if (ret!=ESP_OK) {
    //     return ret;
    // }
    // adc_digi_output_data_t *adc_data;
    // int gpio_pin_num = 0;
    // for (int i = 0; i < ret_num; i += SOC_ADC_DIGI_RESULT_BYTES) {
    //     adc_data = (void*)&bufresult[i];
    //     adc_continuous_channel_to_io(ADC_UNIT_1, adc_data->type1.channel, &gpio_pin_num); //adc_data->type2.unit
    //     // customlog(ret, 0, TAG_GPIO, "ret %s, ret_num is %"PRIu32" bytes", esp_err_to_name(ret), ret_num);
    //     if (adc_data->type1.channel < SOC_ADC_CHANNEL_NUM(ADC_UNIT_1)) {
    //         customlog(ESP_OK, 0, TAG_GPIO, "(%d) Unit %"PRIu16" Channel: %"PRIu16", GPIO: %d, Value: %"PRIu16", raw data: %"PRIu16, i, adc_data->type2.unit, adc_data->type1.channel, gpio_pin_num, adc_data->type1.data, adc_data->val);
    //     } else {
    //         customlog(ESP_FAIL, 0, TAG_GPIO, "(%d) Invalid data Unit %"PRIu16" Channel: %"PRIu16", GPIO: %d, Value: %"PRIu16", raw data: %"PRIu16, i, adc_data->type2.unit, adc_data->type1.channel, gpio_pin_num, adc_data->type1.data, adc_data->val);
    //     }
    // }
    // vTaskDelay(1);

    // // Send the mean value to the main task
    // // xQueueSend(adc_queue, &mean, portMAX_DELAY);

    // // vTaskDelete(NULL);
    return ESP_OK;
}

int currents[ADC_CONTINUOUS_READ_LEN] = {0};
uint8_t time_diffs[ADC_CONTINUOUS_READ_LEN] = {0};
static void read_sensors(pin_hashtable_out_t *targettable, uint16_t iter_i, uint8_t task_delay_time)
{
    // adc_channel_t adc_channels[] = {ADC_CHANNEL_3, ADC_CHANNEL_6, ADC_CHANNEL_7};
    vTaskDelay(task_delay_time);
    int tempint = 0;
    int64_t timeB = esp_timer_get_time();
    ESP_ERROR_CHECK(adc_oneshot_read(oneshot_adc_handle, ADC_CHANNEL_0, &currents[iter_i])); //GPIO36=VP
    int64_t timeC = esp_timer_get_time();
    time_diffs[iter_i] = (uint8_t)(timeC - timeB);
    ESP_ERROR_CHECK(adc_oneshot_read(oneshot_adc_handle, ADC_CHANNEL_3, &tempint)); //GPIO39=VN
    targettable->p_i_amblight = tempint; // direct assignment would cause error and thus make a detour
    ESP_ERROR_CHECK(adc_oneshot_read(oneshot_adc_handle, ADC_CHANNEL_6, &tempint)); //GPIO34
    targettable->p_i_ch4 = tempint;
    ESP_ERROR_CHECK(adc_oneshot_read(oneshot_adc_handle, ADC_CHANNEL_7, &tempint)); //GPIO35
    targettable->p_i_co = tempint;
}

static void calculate_current(pin_hashtable_out_t * targettable)
{
    // 1 second = 1 000 000 microseconds
    // 60Hz = 1cycle 16666.6666667 microseconds
    // ESP-IDF Vout = Dout * Vmax / Dmax
    // Vout Digital output result, standing for the voltage.
    // Dout ADC raw digital reading result.
    // Vmax Maximum measurable input analog voltage, this is related to the ADC attenuation, please refer to TRM > On-Chip Sensor and Analog Signal Processing.
    // Dmax Maximum of the output ADC raw digital reading result, which is 2^bitwidth, where bitwidth is the :cpp:member::adc_oneshot_chan_cfg_t:bitwidth configured before.

    // // continuous_adc_read(&targettable);
    uint32_t sum_current = 0;
    uint32_t sum_timediff = 0;
    uint16_t max_current = 0;
    uint8_t max_current_i = 0;
    uint16_t min_current = 4096;
    uint8_t min_current_i = 0;
    for (uint16_t i = 0; i < ADC_CONTINUOUS_READ_LEN; i++) {
        sum_current += currents[i];
        sum_timediff += time_diffs[i];
        if (currents[i]<min_current) {
            min_current = currents[i];
            min_current_i = i;
        }
        if (currents[i]>max_current) {
            max_current = currents[i];
            max_current_i = i;
        }
        // customlog(ESP_OK, 0, TAG_GPIO, "current[%d] = %hu, time_diff[%d] = %d ms", i, currents[i], i, time_diffs[i]);
    }
    uint16_t meancurrent = sum_current / ADC_CONTINUOUS_READ_LEN;
    targettable->p_i_current = (int)(meancurrent + 0);
    uint8_t meantimediff = sum_timediff / ADC_CONTINUOUS_READ_LEN;
    customlog(ESP_OK, 0, TAG_GPIO,
        "mean current %" PRIu16", max current %" PRIu16 ", min current %" PRIu16 " mean timediff %" PRIu8,
        meancurrent, max_current, min_current, meantimediff);
}

static void read_additional_sensors_and_publish(pin_hashtable_out_t targettable, ds18b20_device_handle_t ds18b20handle0)
{
    ESP_ERROR_CHECK(ds18b20_trigger_temperature_conversion(ds18b20handle0));
    ESP_ERROR_CHECK(ds18b20_get_temperature(ds18b20handle0, &targettable.p_i_ext_temp));
    targettable.p_i_humanpresence = gpio_get_level(GPIO_NUM_14);

    cJSON *json = create_json_from_struct(targettable);
    char *json_str = cJSON_PrintUnformatted(json);
    esp_mqtt_client_publish(mqtt_client, HASHTABLE_FIND(hash_nvs_stores, "mqttpubtopic"), json_str, 0, 0, 0);
    cJSON_free(json_str);
    cJSON_Delete(json);
}
// static void continuous_adc_init(adc_continuous_handle_t *out_handle)
// {
//     // void *arg
//     // Configure ADC
//     gpio_num_t target_pins[] = {GPIO_NUM_36,GPIO_NUM_39};
//     uint8_t channel_num = sizeof(target_pins)/sizeof(gpio_num_t);
//     adc_continuous_handle_cfg_t adc_handle_cfg = {
//         .max_store_buf_size = 1024,
//         .conv_frame_size = ADC_CONTINUOUS_READ_LEN,
//     };
//     // Configure ADC channel
//     adc_unit_t adc_unit = ADC_UNIT_1;
//     adc_channel_t targetchannel = ADC_CHANNEL_0;
//     uint8_t target_bit_width = SOC_ADC_DIGI_MAX_BITWIDTH;//SOC_ADC_DIGI_MIN_BITWIDTH ; //ADC_BITWIDTH_DEFAULT;
//     uint8_t target_atten = ADC_ATTEN_DB_12; //ADC_ATTEN_DB_0
//     adc_digi_pattern_config_t digi_configs[SOC_ADC_PATT_LEN_MAX];
//     int io_num = 0;
//     for (uint8_t i=0;i<channel_num;i++) {
//         io_num = target_pins[i];
//         adc_continuous_io_to_channel(io_num, &adc_unit, &targetchannel);
//         digi_configs[i].atten = target_atten;
//         digi_configs[i].bit_width = target_bit_width;
//         digi_configs[i].channel = (uint8_t)targetchannel;
//         digi_configs[i].unit = (uint8_t)adc_unit; //the ADC that the IO is subordinate to.
//         customlog(ESP_OK, 0, TAG_GPIO, "setup pin[%d] GPIO %d using unit %d channel %d", i, target_pins[i], adc_unit, targetchannel);
//     }
//     adc_continuous_handle_t adc_handle;
//     memset(&adc_handle, 0, sizeof(adc_continuous_handle_t));
//     adc_continuous_config_t adc_config = {
//         .pattern_num = channel_num,
//         .adc_pattern = digi_configs,
//         .sample_freq_hz = 20*1000, // upper (2*1000*1000)
//         .conv_mode = ADC_CONV_SINGLE_UNIT_1,
//         .format = ADC_DIGI_OUTPUT_FORMAT_TYPE1
//     };
//     esp_err_t err;
//     err = adc_continuous_new_handle(&adc_handle_cfg, &adc_handle);
//     customlog(err, 1, TAG_GPIO, "Initialize ADC continuous driver and get a handle: %s", esp_err_to_name(err));
//     err = adc_continuous_config(adc_handle, &adc_config);
//     customlog(err, 1, TAG_GPIO, "Set ADC continuous mode required configurations: %s", esp_err_to_name(err));


//     *out_handle = adc_handle;
// }

// static TaskHandle_t s_task_handle;
// static bool IRAM_ATTR s_conv_done_cb(adc_continuous_handle_t handle, const adc_continuous_evt_data_t *edata, void *user_data)
// {
//     BaseType_t mustYield = pdFALSE;
//     //Notify that ADC continuous driver has done enough number of conversions
//     vTaskNotifyGiveFromISR(s_task_handle, &mustYield);
//     // for (uint32_t i=0; i<sizeof(*edata->conv_frame_buffer); i+=edata->size) {
//     // ESP_EARLY_LOGI(TAG_GPIO, "(i %"PRIu32") %"PRIu8, edata->conv_frame_buffer[0]);
//     // }
//     return (mustYield == pdTRUE);
// }


void setup_sleep_mode(void) {
    esp_err_t ret;
    ret = esp_sleep_enable_wifi_wakeup();
    customlog(ret, 0, TAG_POWER, "setup wake up from wifi: %s", esp_err_to_name(ret));
    ret = esp_wifi_set_ps(WIFI_PS_NONE);
    customlog(ret, 0, TAG_POWER, "preventing ESP32 from entering sleep mode: %s", esp_err_to_name(ret));
}

void perform_ota_self_test() {
    // Perform the self-test procedure
    // This is a placeholder function, replace with your actual self-test logic

    bool test_passed = true;  // Assume the test passed, set to false if the test fails

    if (test_passed) {
        customlog(ESP_OK, 0, TAG_OTA, "Self-test passed, marking app as valid");
        esp_ota_mark_app_valid_cancel_rollback();
    } else {
        customlog(ESP_FAIL, 0, TAG_OTA, "Self-test failed, rolling back to previous app");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}

void app_main(void)
{
    memset(&pin_hashtable_mqttout, 0, sizeof(pin_hashtable_out_t));
    // ESP_ERROR_CHECK(heap_trace_init_standalone(trace_record, NUM_HEAP_TRACE_RECORDS));
    // ESP_ERROR_CHECK(heap_trace_start(HEAP_TRACE_LEAKS));
    // ESP_ERROR_CHECK(nvs_flash_init());
    initialize_get_nvs_stores();
    initialize_wifi();
    // setup_sleep_mode();
    // Start web server
    start_webserver();
    gpio_init();

    configure_oneshot_adc();
    // s_task_handle = xTaskGetCurrentTaskHandle();
    // adc_continuous_handle_t adc_continuous_handle;
    // continuous_adc_init(&adc_continuous_handle);
    // adc_continuous_evt_cbs_t cbs = {
    //     .on_conv_done = s_conv_done_cb,
    // };
    // ESP_ERROR_CHECK(adc_continuous_register_event_callbacks(adc_continuous_handle, &cbs, NULL));
    // Start ADC continuous mode
    esp_err_t err;
    // err = adc_continuous_start(adc_continuous_handle);
    // customlog(err, 0, TAG_GPIO, "continuous ADC start: %s", esp_err_to_name(err));

    mqtt_app_start();
    initialize_ntp();
    ds18b20_device_handle_t detected_handle = initialize_one_wire();

    // check which partition is in use and adopt ota process
    const esp_partition_t *boot_partition = esp_ota_get_boot_partition();
    onebit_t boot_test = ONE_BIT_FIELD(0);
    onebit_t boot_partition_retrieval = ONE_BIT_FIELD((boot_partition != NULL) ? 1 : 0);
    customlog(boot_partition_retrieval.bit ? ESP_OK : ESP_FAIL, 0, TAG_OTA, "%s to get boot partition", (boot_partition_retrieval.bit) ? "succeeds" : "failed" );
    onebit_t gotpart_and_fac_in_use = ONE_BIT_FIELD(boot_partition_retrieval.bit && (boot_partition->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY));
    customlog(ESP_OK, 0, TAG_OTA, "Factory partition is%s detected/inuse.", (gotpart_and_fac_in_use.bit) ? "" : " not");

    uint8_t iter_i = 0;
    uint16_t iter_i_sensor_reading = 0;
    uint16_t current_reading = 0;
    uint8_t task_delay_time = 0;
    int64_t timeA = 0;
    int64_t timeB = 0;
    uint16_t total_time = 0;
    while (1) {
        pin_hashtable_mqttout.j_gotip = gotip;
        customlog(ESP_OK, 0, TAG_GPIO, "iter_i %" PRIu8 ", task_delay_time %" PRIu8, iter_i, task_delay_time);
        // ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        // adc_oneshot_unit_handle_t adc_continuous_handle = oneshot_adc_handle;
        // err = continuous_adc_read(adc_continuous_handle, pin_hashtable_mqttout);
        iter_i_sensor_reading = 0;
        task_delay_time = 0;
        timeA = esp_timer_get_time();
        while (iter_i_sensor_reading < ADC_CONTINUOUS_READ_LEN) {
            read_sensors(&pin_hashtable_mqttout, iter_i_sensor_reading, task_delay_time);
            if (currents[iter_i_sensor_reading]>5000) { //==0
                task_delay_time += 5;
            } else {
                task_delay_time = (task_delay_time>=5) ? task_delay_time-5 : task_delay_time;
                iter_i_sensor_reading += 1;
            }
        }
        timeB = esp_timer_get_time();
        total_time = (uint16_t)(timeB - timeA);
        customlog(ESP_OK, 0, TAG_GPIO, "total_time %" PRIu16, total_time);
        calculate_current(&pin_hashtable_mqttout);
        read_additional_sensors_and_publish(pin_hashtable_mqttout, detected_handle);
        set_pins_level(pin_hashtable_mqttout);
        if (iter_i % 100 == 0) {
            print_chip_info();
            print_current_ip();
            // heap_trace_dump();
        }
        if (!boot_test.bit && !gotpart_and_fac_in_use.bit && iter_i==1 && boot_partition_retrieval.bit) {
            perform_ota_self_test();
            boot_test.bit = 1;
        }
        iter_i = (iter_i>250) ? 0 : iter_i+1;
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }

    // Stop ADC continuous mode
    // ESP_ERROR_CHECK(adc_continuous_stop(adc_continuous_handle));
    // ESP_ERROR_CHECK(adc_continuous_deinit(adc_continuous_handle));
}