/*
 * Licensed to the OpenAirInterface (OAI) Software Alliance under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.
 * The OpenAirInterface Software Alliance licenses this file to You under
 * the OAI Public License, Version 1.1  (the "License"); you may not use this file
 * except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.openairinterface.org/?page_id=698
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *-------------------------------------------------------------------------------
 * For more information about the OpenAirInterface (OAI) Software Alliance:
 *      contact@openairinterface.org
 *-------------------------------------------------------------------------------
 * 
 * ODINE xApp - KPM Metrics Collection
 * 
 * This xApp follows the SAME approach as the sample xApp (xapp_es_with_cell_util.c):
 * 1. Uses Format 4 subscription (condition-based) to get Format 3 messages
 * 2. Processes ALL metrics that the simulator generates using string matching
 * 3. Categorizes metrics by RAN function (CU-CP, CU-UP, DU)
 * 
 * The simulator generates ALL available metrics regardless of KPM function description.
 * We just need to process them using string matching like the sample xApp does.
 */

#include "../../../../src/xApp/e42_xapp_api.h"
#include "../../../../src/util/time_now_us.h"
#include "../../../../src/util/alg_ds/ds/lock_guard/lock_guard.h"
#include "../../../../src/sm/rc_sm/rc_sm_id.h"
#include "../../../../src/sm/rc_sm/ie/rc_data_ie.h"
#include "../../../../src/util/e.h"
#include "../../../../src/sm/kpm_sm/kpm_sm_id_wrapper.h"
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <time.h>

static uint64_t period_ms = 1000;  // EXACT SAME as sample xApp
static pthread_mutex_t mtx;
static int measurement_counter = 0;

// Global handles for subscriptions
static sm_ans_xapp_t *kpm_handles = NULL;
static int num_kpm_handles = 0;

// Function declarations
static bool eq_sm(sm_ran_function_t const* elem, int const id);
static kpm_sub_data_t gen_kpm_subs(kpm_ran_function_def_t const* ran_func, int report_style_index);
static size_t find_sm_idx(sm_ran_function_t const* rf, size_t len_rf, bool (*eq)(sm_ran_function_t const*, int const), int id);
static kpm_act_def_t fill_report_style_3(ric_report_style_item_t const* report_item);
static kpm_act_def_t fill_report_style_4(ric_report_style_item_t const* report_item);
static kpm_act_def_format_1_t fill_act_def_frm_1(ric_report_style_item_t const* report_item);
static test_info_lst_t filter_predicate(test_cond_type_e type, test_cond_e cond, int value);
static label_info_lst_t fill_kpm_label(void);
static void print_readable_timestamp(uint64_t timestamp_us);

// Function pointer array for action definition generation
typedef kpm_act_def_t (*fill_kpm_act_def)(ric_report_style_item_t const* report_item);

static fill_kpm_act_def get_kpm_act_def[END_RIC_SERVICE_REPORT] = 
{
    NULL,                    // STYLE_1_RIC_SERVICE_REPORT (index 0)
    NULL,                    // STYLE_2_RIC_SERVICE_REPORT (index 1)
    fill_report_style_3,     // STYLE_3_RIC_SERVICE_REPORT (index 2) - UE-level measurements
    fill_report_style_4,     // STYLE_4_RIC_SERVICE_REPORT (index 3) - Condition-based measurements
    NULL,                    // STYLE_5_RIC_SERVICE_REPORT (index 4)
};

static void stop_and_exit()
{
    printf("\n[ODINE] Stopping xApp and cleaning up...\n");
    
    // Remove KPM handles
    for(int i = 0; i < num_kpm_handles; i++){
        if(kpm_handles[i].success) {
            rm_report_sm_xapp_api(kpm_handles[i].u.handle);
        }
    }
    if(kpm_handles) free(kpm_handles);

    sleep(1);

    // Stop the xApp
    while (try_stop_xapp_api() == false)
        usleep(1000);

    pthread_mutex_destroy(&mtx);

    printf("[ODINE] xApp stopped successfully\n");
    exit(EXIT_SUCCESS);
}

static void sig_handler(int sig_num)
{
    printf("\n[ODINE] Ending the xApp with signal number = %d. Please wait...\n", sig_num);
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, stop_and_exit);
}

// KPM callback for Format 1 (Cell-level measurements)
static void sm_cb_kpm_format1(sm_ag_if_rd_t const *rd)
{
    assert(rd != NULL);
    assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
    assert(rd->ind.type == KPM_STATS_V3_0);

    kpm_ind_msg_format_1_t const *msg_frm_1 = &rd->ind.kpm.ind.msg.frm_1;
    
    lock_guard(&mtx);
    measurement_counter++;
    
    printf("\n=== KPM FORMAT 1 - CELL LEVEL MEASUREMENTS #%d ===\n", measurement_counter);
    printf("Timestamp: ");
    print_readable_timestamp(time_now_us());
    printf("\n");
    printf("Measurement Data List Length: %zu\n", msg_frm_1->meas_data_lst_len);
    printf("Measurement Info List Length: %zu\n", msg_frm_1->meas_info_lst_len);

    // Print all available measurements
    for (size_t j = 0; j < msg_frm_1->meas_data_lst_len; j++) {
        printf("\n--- Measurement Data Set %zu ---\n", j);
        printf("Measurement Record Length: %zu\n", msg_frm_1->meas_data_lst[j].meas_record_len);
        
        for (size_t z = 0; z < msg_frm_1->meas_data_lst[j].meas_record_len; z++) {
            if (z < msg_frm_1->meas_info_lst_len) {
                // Get measurement name
                char meas_name[256] = {0};
                if (msg_frm_1->meas_info_lst[z].meas_type.type == NAME_MEAS_TYPE) {
                    size_t name_len = msg_frm_1->meas_info_lst[z].meas_type.name.len;
                    if (name_len < sizeof(meas_name)) {
                        memcpy(meas_name, msg_frm_1->meas_info_lst[z].meas_type.name.buf, name_len);
                        meas_name[name_len] = '\0';
                    }
                }
                
                // Get measurement value
                if (msg_frm_1->meas_data_lst[j].meas_record_lst[z].value == INTEGER_MEAS_VALUE) {
                    printf("  %s = %u\n", meas_name, msg_frm_1->meas_data_lst[j].meas_record_lst[z].int_val);
                } else if (msg_frm_1->meas_data_lst[j].meas_record_lst[z].value == REAL_MEAS_VALUE) {
                    printf("  %s = %f\n", meas_name, msg_frm_1->meas_data_lst[j].meas_record_lst[z].real_val);
                } else if (msg_frm_1->meas_data_lst[j].meas_record_lst[z].value == NO_VALUE_MEAS_VALUE) {
                    printf("  %s = NO_VALUE\n", meas_name);
                }
            }
        }
        
        if (msg_frm_1->meas_data_lst[j].incomplete_flag && *msg_frm_1->meas_data_lst[j].incomplete_flag == TRUE_ENUM_VALUE) {
            printf("  WARNING: Measurement Record not reliable\n");
        }
    }
}

// KPM callback for Format 2 (Condition-based measurements)
static void sm_cb_kpm_format2(sm_ag_if_rd_t const *rd)
{
    assert(rd != NULL);
    assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
    assert(rd->ind.type == KPM_STATS_V3_0);

    kpm_ind_msg_format_2_t const *msg_frm_2 = &rd->ind.kpm.ind.msg.frm_2;
    
    lock_guard(&mtx);
    measurement_counter++;
    
    printf("\n=== KPM FORMAT 2 - CONDITION-BASED MEASUREMENTS #%d ===\n", measurement_counter);
    printf("Timestamp: ");
    print_readable_timestamp(time_now_us());
    printf("\n");
    printf("Measurement Data List Length: %zu\n", msg_frm_2->meas_data_lst_len);
    printf("Measurement Info Cond UE List Length: %zu\n", msg_frm_2->meas_info_cond_ue_lst_len);

    for (size_t i = 0; i < msg_frm_2->meas_info_cond_ue_lst_len; i++) {
        printf("\n--- Condition %zu ---\n", i);
        printf("Matching Condition List Length: %zu\n", msg_frm_2->meas_info_cond_ue_lst[i].matching_cond_lst_len);
        printf("UE ID Matched List Length: %zu\n", msg_frm_2->meas_info_cond_ue_lst[i].ue_id_matched_lst_len);
        
        // Print matched UEs
        if (msg_frm_2->meas_info_cond_ue_lst[i].ue_id_matched_lst != NULL) {
            for (size_t j = 0; j < msg_frm_2->meas_info_cond_ue_lst[i].ue_id_matched_lst_len; j++) {
                switch (msg_frm_2->meas_info_cond_ue_lst[i].ue_id_matched_lst[j].type) {
                case GNB_UE_ID_E2SM:
                    printf("  UE #%zu: gNB UE ID = %lu\n", j+1, 
                           msg_frm_2->meas_info_cond_ue_lst[i].ue_id_matched_lst[j].gnb.amf_ue_ngap_id);
                    break;
                case GNB_DU_UE_ID_E2SM:
                    printf("  UE #%zu: gNB-DU UE ID = %u\n", j+1,
                           msg_frm_2->meas_info_cond_ue_lst[i].ue_id_matched_lst[j].gnb_du.gnb_cu_ue_f1ap);
                    break;
                default:
                    printf("  UE #%zu: Unknown UE ID type\n", j+1);
                    break;
                }
            }
        }
    }
}

// Helper function to check if measurement name contains a substring
static bool is_meas_name_contains(const uint8_t* meas_name, const char* substring) 
{
    return strstr((const char*)meas_name, substring) != NULL;
}

// Helper function to convert timestamp to readable format
static void print_readable_timestamp(uint64_t timestamp_us)
{
    // Convert microseconds to seconds
    time_t timestamp_sec = timestamp_us / 1000000;
    
    // Convert to local time
    struct tm *local_time = localtime(&timestamp_sec);
    
    if (local_time != NULL) {
        // Format: YYYY-MM-DD HH:MM:SS.microseconds
        printf("%04d-%02d-%02d %02d:%02d:%02d.%06lu",
               local_time->tm_year + 1900,  // tm_year is years since 1900
               local_time->tm_mon + 1,      // tm_mon is 0-11
               local_time->tm_mday,
               local_time->tm_hour,
               local_time->tm_min,
               local_time->tm_sec,
               timestamp_us % 1000000);     // microseconds part
    } else {
        // Fallback to raw timestamp if conversion fails
        printf("%lu (conversion failed)", timestamp_us);
    }
}

// Process KPM measurements like the sample xApp does - this gets ALL metrics
static void log_kpm_measurements(kpm_ind_msg_format_1_t const* msg_frm_1)
{
    assert(msg_frm_1->meas_info_lst_len > 0 && "Cannot correctly print measurements");

    if (msg_frm_1->meas_info_lst_len != msg_frm_1->meas_data_lst_len) {
        printf("Error: meas_info_lst_len= (%zu) not equal meas_data_lst_len= (%zu)\n", 
               msg_frm_1->meas_info_lst_len, msg_frm_1->meas_data_lst_len);
        return;
    }

    // Process ALL measurements like the sample xApp does
    for (size_t i = 0; i < msg_frm_1->meas_info_lst_len; i++) {
        meas_type_t const meas_type = msg_frm_1->meas_info_lst[i].meas_type;
        meas_data_lst_t const data_item = msg_frm_1->meas_data_lst[i];

        for (size_t j = 0; j < data_item.meas_record_len; j++) {
            meas_record_lst_t const record_item = data_item.meas_record_lst[j];

            if (meas_type.type == NAME_MEAS_TYPE) {
                // Process ALL metric types - handle both INTEGER and REAL values uniformly
                double metric_value = 0.0;
                const char* value_str = "";
                
                if (record_item.value == INTEGER_MEAS_VALUE) {
                    metric_value = (double)record_item.int_val;
                    value_str = "%.0f";
                } else if (record_item.value == REAL_MEAS_VALUE) {
                    metric_value = record_item.real_val;
                    value_str = "%.6f";
                } else if (record_item.value == NO_VALUE_MEAS_VALUE) {
                    printf("    %s = NO_VALUE\n", meas_type.name.buf);
                    continue;
                } else {
                    printf("    %s = UNKNOWN_VALUE_TYPE\n", meas_type.name.buf);
                    continue;
                }
                
                printf("    %s = ", meas_type.name.buf);
                printf(value_str, metric_value);
                printf("\n");
                
                // Categorize metrics - unified for both INTEGER and REAL values
                if (is_meas_name_contains(meas_type.name.buf, "DRB.EstabSucc.5QI.UEID")) {
                    printf("      [CU-CP] DRB Establishment Success\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.RelActNbr.5QI.UEID")) {
                    printf("      [CU-CP] DRB Release Active Number\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDl.1.UEID")) {
                    printf("      [DU] Total Downlink Transport Blocks\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.UEID")) {
                    printf("      [DU] Initial Transmission TBs\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.Qpsk.UEID")) {
                    printf("      [DU] QPSK Initial TBs\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.16Qam.UEID")) {
                    printf("      [DU] 16QAM Initial TBs\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.64Qam.UEID")) {
                    printf("      [DU] 64QAM Initial TBs\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.ErrTotalNbrDl.1.UEID")) {
                    printf("      [DU] Error Transport Blocks\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "RRU.PrbUsedDl.UEID")) {
                    printf("      [DU] PRB Usage Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin1.UEID")) {
                    printf("      [DU] MCS Distribution Bin 1\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin2.UEID")) {
                    printf("      [DU] MCS Distribution Bin 2\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin3.UEID")) {
                    printf("      [DU] MCS Distribution Bin 3\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin4.UEID")) {
                    printf("      [DU] MCS Distribution Bin 4\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin5.UEID")) {
                    printf("      [DU] MCS Distribution Bin 5\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin6.UEID")) {
                    printf("      [DU] MCS Distribution Bin 6\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin34.UEID")) {
                    printf("      [DU] SINR Distribution Bin 34\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin46.UEID")) {
                    printf("      [DU] SINR Distribution Bin 46\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin58.UEID")) {
                    printf("      [DU] SINR Distribution Bin 58\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin70.UEID")) {
                    printf("      [DU] SINR Distribution Bin 70\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin82.UEID")) {
                    printf("      [DU] SINR Distribution Bin 82\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin94.UEID")) {
                    printf("      [DU] SINR Distribution Bin 94\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin127.UEID")) {
                    printf("      [DU] SINR Distribution Bin 127\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.BufferSize.Qos.UEID")) {
                    printf("      [DU] RLC Buffer Occupancy\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.UEThpDl.UEID")) {
                    printf("      [DU] UE Throughput Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduVolumeDl_Filter.UEID")) {
                    printf("      [CU-UP] PDCP SDU Volume Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpPduNbrDl.Qos.UEID")) {
                    printf("      [CU-UP] PDCP PDU Number Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L3servingSINR3gpp_cell_")) {
                    printf("      [CU-CP] Serving Cell SINR\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "L3neighSINRListOf_UEID_")) {
                    printf("      [CU-CP] Neighbor Cell SINR\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.RlcSduDelayDl")) {
                    printf("      [CU-UP] RLC SDU Delay Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduDelayDl.UEID")) {
                    printf("      [CU-UP] PDCP SDU Delay Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduBitRateDl.UEID")) {
                    printf("      [CU-UP] PDCP SDU Bit Rate Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "Tot.PdcpSduNbrDl.UEID")) {
                    printf("      [CU-UP] Total PDCP SDU Number Downlink\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "QosFlow.PdcpPduVolumeDL_Filter.UEID")) {
                    printf("      [CU-UP] QoS Flow PDCP PDU Volume\n");
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.UEThpDlPdcpBased.UEID")) {
                    printf("      [DU] UE Throughput Downlink (PDCP-based)\n");
                } else {
                    printf("      [UNKNOWN] %s\n", meas_type.name.buf);
                }
            }
        }
    }
}

// Enhanced KPM callback for Format 3 (UE-level measurements) - handles ALL metrics
static void sm_cb_kpm_format3(sm_ag_if_rd_t const *rd)
{
    assert(rd != NULL);
    assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
    assert(rd->ind.type == KPM_STATS_V3_0);

    kpm_ind_msg_format_3_t const *msg_frm_3 = &rd->ind.kpm.ind.msg.frm_3;
    
    lock_guard(&mtx);
    measurement_counter++;
    
    printf("\n=== KPM FORMAT 3 - UE-LEVEL MEASUREMENTS #%d ===\n", measurement_counter);
    printf("Timestamp: ");
    print_readable_timestamp(time_now_us());
    printf("\n");
    printf("UE Measurement Report List Length: %zu\n", msg_frm_3->ue_meas_report_lst_len);

    for (size_t i = 0; i < msg_frm_3->ue_meas_report_lst_len; i++) {
        printf("\n--- UE Report %zu ---\n", i);
        
        // Print UE ID
        ue_id_e2sm_t const ue_id = msg_frm_3->meas_report_per_ue[i].ue_meas_report_lst;
        switch (ue_id.type) {
        case GNB_UE_ID_E2SM:
            printf("  UE ID: gNB UE ID = %lu\n", ue_id.gnb.amf_ue_ngap_id);
            break;
        case GNB_DU_UE_ID_E2SM:
            printf("  UE ID: gNB-DU UE ID = %u\n", ue_id.gnb_du.gnb_cu_ue_f1ap);
            break;
        case GNB_CU_UP_UE_ID_E2SM:
            printf("  UE ID: gNB-CU-UP UE ID = %u\n", ue_id.gnb_cu_up.gnb_cu_cp_ue_e1ap);
            break;
        default:
            printf("  UE ID: Unknown type\n");
            break;
        }
        
        // Print measurements with enhanced processing
        kpm_ind_msg_format_1_t const *ind_msg = &msg_frm_3->meas_report_per_ue[i].ind_msg_format_1;
        printf("  Measurement Data List Length: %zu\n", ind_msg->meas_data_lst_len);
        printf("  Measurement Info List Length: %zu\n", ind_msg->meas_info_lst_len);
        
        // Process measurements using the same approach as sample xApp
        // This processes Format 1 messages that contain ALL metrics from simulator
        log_kpm_measurements(ind_msg);
    }
}

// Generic KPM callback that handles all formats
static void sm_cb_kpm(sm_ag_if_rd_t const *rd)
{
    assert(rd != NULL);
    assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
    assert(rd->ind.type == KPM_STATS_V3_0);

    kpm_ind_data_t const *ind = &rd->ind.kpm.ind;
    
    switch (ind->msg.type) {
    case FORMAT_1_INDICATION_MESSAGE:
        sm_cb_kpm_format1(rd);
        break;
    case FORMAT_2_INDICATION_MESSAGE:
        sm_cb_kpm_format2(rd);
        break;
    case FORMAT_3_INDICATION_MESSAGE:
        sm_cb_kpm_format3(rd);
        break;
    default:
        printf("[ODINE] Unknown KPM message format: %d\n", ind->msg.type);
        break;
    }
}

// Generate KPM subscription - EXACT SAME as sample xApp
static kpm_sub_data_t gen_kpm_subs(kpm_ran_function_def_t const* ran_func, int report_style_index) 
{
    assert(ran_func != NULL);
    assert(ran_func->ric_event_trigger_style_list != NULL);

    kpm_sub_data_t kpm_sub = {0};

    // Generate Event Trigger - EXACT SAME as sample xApp
    assert(ran_func->ric_event_trigger_style_list[0].format_type == FORMAT_1_RIC_EVENT_TRIGGER);
    kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
    kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = period_ms;

    // Generate Action Definition - EXACT SAME as sample xApp
    kpm_sub.sz_ad = 1;
    kpm_sub.ad = calloc(kpm_sub.sz_ad, sizeof(kpm_act_def_t));
    assert(kpm_sub.ad != NULL && "Memory exhausted");

    // Multiple Action Definitions in one SUBSCRIPTION message is not supported in this project
    // Multiple REPORT Styles = Multiple Action Definition = Multiple SUBSCRIPTION messages
    // EXACT SAME as sample xApp - use hardcoded index 0
    ric_report_style_item_t* const report_item = &ran_func->ric_report_style_list[0];
    ric_service_report_e const report_style_type = report_item->report_style_type;
    
    printf("[ODINE] Using report style 0: type=%d, format=%d (EXACT SAME as sample xApp)\n", 
           report_style_type, report_item->act_def_format_type);
    
    // Use function pointer array to get the appropriate action definition - EXACT SAME as sample xApp
    *kpm_sub.ad = get_kpm_act_def[report_style_type](report_item);

    return kpm_sub;
}

// Helper function to find SM index
static size_t find_sm_idx(sm_ran_function_t const* rf, size_t len_rf, bool (*eq)(sm_ran_function_t const*, int const), int id)
{
    for (size_t i = 0; i < len_rf; i++) {
        if (eq(&rf[i], id)) {
            return i;
        }
    }
    assert(false && "SM not found");
    return 0;
}



// Fill action definition format 3 (UE-level measurements) - for systems that only have Format 3
static kpm_act_def_t fill_report_style_3(ric_report_style_item_t const* report_item) 
{
    assert(report_item != NULL);
    assert(report_item->act_def_format_type == FORMAT_3_ACTION_DEFINITION);

    kpm_act_def_t act_def = {.type = FORMAT_3_ACTION_DEFINITION};

    // Fill measurement info for Format 3
    act_def.frm_3.meas_info_lst_len = report_item->meas_info_for_action_lst_len;
    act_def.frm_3.meas_info_lst = calloc(act_def.frm_3.meas_info_lst_len, sizeof(meas_info_format_3_lst_t));
    assert(act_def.frm_3.meas_info_lst != NULL && "Memory exhausted");

    for (size_t i = 0; i < act_def.frm_3.meas_info_lst_len; i++) {
        meas_info_format_3_lst_t* meas_item = &act_def.frm_3.meas_info_lst[i];
        meas_item->meas_type.type = NAME_MEAS_TYPE;
        meas_item->meas_type.name = copy_byte_array(report_item->meas_info_for_action_lst[i].name);
        
        // Format 3 requires matching conditions (not label info)
        meas_item->matching_cond_lst_len = 1;
        meas_item->matching_cond_lst = calloc(1, sizeof(matching_condition_format_3_lst_t));
        assert(meas_item->matching_cond_lst != NULL && "Memory exhausted");
        
        // Set up matching condition (simplified - just use IsStat < 100 to match all)
        meas_item->matching_cond_lst[0].test_info_lst.test_cond_type = IsStat_TEST_COND_TYPE;
        meas_item->matching_cond_lst[0].test_info_lst.IsStat = TRUE_TEST_COND_TYPE;
        meas_item->matching_cond_lst[0].test_info_lst.test_cond = calloc(1, sizeof(test_cond_e));
        *meas_item->matching_cond_lst[0].test_info_lst.test_cond = LESSTHAN_TEST_COND;
        meas_item->matching_cond_lst[0].test_info_lst.test_cond_value = calloc(1, sizeof(test_cond_value_t));
        meas_item->matching_cond_lst[0].test_info_lst.test_cond_value->type = INTEGER_TEST_COND_VALUE;
        meas_item->matching_cond_lst[0].test_info_lst.test_cond_value->int_value = calloc(1, sizeof(int64_t));
        *meas_item->matching_cond_lst[0].test_info_lst.test_cond_value->int_value = 100;
        
        // Optional bin range definition
        meas_item->bin_range_def = NULL;
    }

    // Set granularity period
    act_def.frm_3.gran_period_ms = period_ms;
    
    // Optional cell global ID
    act_def.frm_3.cell_global_id = NULL;

    printf("[ODINE] Format 3: Created action definition with %zu measurements\n", 
           report_item->meas_info_for_action_lst_len);

    return act_def;
}

// Fill action definition format 4 (Condition-based measurements) - LIKE SAMPLE XAPP
static kpm_act_def_t fill_report_style_4(ric_report_style_item_t const* report_item) 
{
    assert(report_item != NULL);
    assert(report_item->act_def_format_type == FORMAT_4_ACTION_DEFINITION);

    kpm_act_def_t act_def = {.type = FORMAT_4_ACTION_DEFINITION};

    // Fill matching condition - use same condition as sample xApp
    act_def.frm_4.matching_cond_lst_len = 1;
    act_def.frm_4.matching_cond_lst =
        calloc(act_def.frm_4.matching_cond_lst_len, sizeof(matching_condition_format_4_lst_t));
    assert(act_def.frm_4.matching_cond_lst != NULL && "Memory exhausted");
    
    // Use same condition as sample xApp: IsStat < 40 (to get all UEs)
    test_cond_type_e const type = IsStat_TEST_COND_TYPE;
    test_cond_e const condition = LESSTHAN_TEST_COND;  // Same as sample xApp
    int const value = 40;  // Same as sample xApp
    act_def.frm_4.matching_cond_lst[0].test_info_lst = filter_predicate(type, condition, value);

    // Fill Action Definition Format 1
    act_def.frm_4.action_def_format_1 = fill_act_def_frm_1(report_item);

    printf("[ODINE] Format 4: Created action definition with condition (IsStat < 40) - like sample xApp\n");

    return act_def;
}

// Fill action definition format 1 (Cell-level measurements)
static kpm_act_def_format_1_t fill_act_def_frm_1(ric_report_style_item_t const* report_item) 
{
    assert(report_item != NULL);

    kpm_act_def_format_1_t ad_frm_1 = {0};

    size_t const sz = report_item->meas_info_for_action_lst_len;
    printf("[ODINE] Format 1: Found %zu measurements\n", sz);

    // [1, 65535]
    ad_frm_1.meas_info_lst_len = sz;
    ad_frm_1.meas_info_lst = calloc(sz, sizeof(meas_info_format_1_lst_t));
    assert(ad_frm_1.meas_info_lst != NULL && "Memory exhausted");

    for (size_t i = 0; i < sz; i++) 
    {
        meas_info_format_1_lst_t* meas_item = &ad_frm_1.meas_info_lst[i];
        // 8.3.9
        // Measurement Name
        meas_item->meas_type.type = NAME_MEAS_TYPE;
        meas_item->meas_type.name = copy_byte_array(report_item->meas_info_for_action_lst[i].name);

        // [1, 2147483647]
        // 8.3.11
        meas_item->label_info_lst_len = 1;
        meas_item->label_info_lst = calloc(1, sizeof(label_info_lst_t));
        meas_item->label_info_lst[0] = fill_kpm_label();
        
        printf("[ODINE] Format 1: Added measurement %zu: %.*s\n", i, 
               (int)report_item->meas_info_for_action_lst[i].name.len,
               report_item->meas_info_for_action_lst[i].name.buf);
    }

    ad_frm_1.gran_period_ms = period_ms;

    return ad_frm_1;
}

// Filter predicate for matching conditions
static test_info_lst_t filter_predicate(test_cond_type_e type, test_cond_e cond, int value) 
{
    test_info_lst_t dst = {0};

    dst.test_cond_type = type;
    dst.IsStat = TRUE_TEST_COND_TYPE;

    // Allocate memory for test_cond and set its value
    dst.test_cond = calloc(1, sizeof(test_cond_e));
    assert(dst.test_cond != NULL && "Memory allocation failed for test_cond");
    *dst.test_cond = cond;

    // Allocate memory for test_cond_value
    dst.test_cond_value = calloc(1, sizeof(test_cond_value_t));
    assert(dst.test_cond_value != NULL && "Memory allocation failed for test_cond_value");
    dst.test_cond_value->type = INTEGER_TEST_COND_VALUE;
    dst.test_cond_value->int_value = calloc(1, sizeof(int64_t));
    assert(dst.test_cond_value->int_value != NULL && "Memory allocation failed for int_value");
    *dst.test_cond_value->int_value = value;

    return dst;
}


// Fill KPM label
static label_info_lst_t fill_kpm_label(void) 
{
    label_info_lst_t label_item = {0};

    label_item.noLabel = calloc(1, sizeof(enum_value_e));
    assert(label_item.noLabel != NULL && "Memory exhausted");
    *label_item.noLabel = TRUE_ENUM_VALUE;

    return label_item;
}

// Helper function to compare SM function IDs
static bool eq_sm(sm_ran_function_t const* elem, int const id) 
{
    if (elem->id == id)
        return true;
    return false;
}

int main(int argc, char *argv[])
{
    // Signal handler
    signal(SIGINT, sig_handler);

    fr_args_t args = init_fr_args(argc, argv);

    // Init the xApp
    init_xapp_api(&args);
    sleep(1);

    e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
    defer({ free_e2_node_arr_xapp(&nodes); });
    assert(nodes.len > 0);

    printf("[ODINE] Connected E2 nodes = %d\n", nodes.len);

    // Initialize mutex
    pthread_mutexattr_t attr = {0};
    pthread_mutex_init(&mtx, &attr);

    // Find KPM function ID
    const int KPM_ran_function = 2; // KPM is typically function ID 2

    // Allocate handles for all nodes
    kpm_handles = calloc(nodes.len, sizeof(sm_ans_xapp_t));
    assert(kpm_handles != NULL && "Memory exhausted");
    num_kpm_handles = nodes.len;

    printf("[ODINE] Subscribing to KPM metrics on all nodes...\n");
    printf("[ODINE] Reporting period = %lu [ms]\n", period_ms);

    // Subscribe to KPM on all nodes using the EXACT same approach as sample xApp
    for (size_t i = 0; i < nodes.len; i++) {
        e2_node_connected_xapp_t* n = &nodes.n[i];
        printf("[ODINE] Subscribing to node ID %d\n", n->id.nb_id.nb_id);
        
        // Print available functions for this node
        for (size_t j = 0; j < n->len_rf; j++) {
            printf("  Available function ID %d\n", n->rf[j].id);
        }

        size_t const idx = find_sm_idx(n->rf, n->len_rf, eq_sm, KPM_ran_function);

        if (n->rf[idx].defn.kpm.ric_report_style_list != NULL) {
            printf("[ODINE] Found KPM report styles for node %d\n", n->id.nb_id.nb_id);
            
            // Use the SAME approach as sample xApp - just use the first report style
            // The sample xApp uses Format 4 which gets ALL metrics regardless of what's listed
            ric_report_style_item_t* const report_item = &n->rf[idx].defn.kpm.ric_report_style_list[0];
            printf("[ODINE] Using report style 0: type=%d, format=%d, measurements=%zu\n", 
                   report_item->report_style_type, report_item->act_def_format_type, 
                   report_item->meas_info_for_action_lst_len);
            
            // Print measurement names for this report style
            for (size_t m = 0; m < report_item->meas_info_for_action_lst_len; m++) {
                char meas_name[256] = {0};
                size_t name_len = report_item->meas_info_for_action_lst[m].name.len;
                if (name_len < sizeof(meas_name)) {
                    memcpy(meas_name, report_item->meas_info_for_action_lst[m].name.buf, name_len);
                    meas_name[name_len] = '\0';
                }
                printf("    Measurement: %s\n", meas_name);
            }
            
            printf("[ODINE] Subscribing using the EXACT SAME approach as sample xApp...\n");
            printf("[ODINE] This will get ALL metrics that the simulator generates...\n");
            
            // Use EXACT same approach as sample xApp - hardcoded index 0
            kpm_sub_data_t kpm_sub = gen_kpm_subs(&n->rf[idx].defn.kpm, 0);
            kpm_handles[i] = report_sm_xapp_api(&n->id, KPM_ran_function, &kpm_sub, sm_cb_kpm);
            
            if (kpm_handles[i].success) {
                printf("[ODINE] Successfully subscribed to KPM on node %d - will receive ALL metrics\n", n->id.nb_id.nb_id);
            } else {
                printf("[ODINE] Failed to subscribe to KPM on node %d\n", n->id.nb_id.nb_id);
            }
            
            free_kpm_sub_data(&kpm_sub);
        } else {
            printf("[ODINE] No KPM report styles available for node %d\n", n->id.nb_id.nb_id);
            kpm_handles[i].success = false;
        }
    }

    printf("[ODINE] All subscriptions completed. Waiting for measurements...\n");
    printf("[ODINE] Press Ctrl+C to stop\n");

    // Keep running to receive measurements
    while (1) {
        sleep(10);
        printf("[ODINE] Still running... (received %d measurements so far)\n", measurement_counter);
    }

    return 0;
}
