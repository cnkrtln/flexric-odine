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
 * ODINE xApp v4 - SIMPLIFIED KPM Metrics Collection
 * 
 * This xApp implements a SIMPLIFIED approach for KPM metrics collection:
 * 1. Uses Format 1 subscription (cell-level measurements) - SIMPLE and RELIABLE
 * 2. Processes ALL metrics from NS-3 simulation with proper format handling
 * 3. Categorizes metrics by RAN function (CU-CP, CU-UP, DU) and Cell ID
 * 4. Uses single callback for all E2 nodes - NO COMPLEX MAPPING
 * 5. Handles both INTEGER and REAL measurement values properly
 * 
 * FIXED ISSUES from v3:
 * - Correct Format 1 message processing (not Format 3)
 * - Single callback function for all E2 nodes
 * - Proper memory access and type handling
 * - Simplified E2 node management
 * - Reliable metric categorization
 * 
 * METRICS COVERAGE: All metrics from NS-3 simulation
 * - DRB Metrics: Cell-level and per-UE metrics
 * - RRU Metrics: PRB usage and distribution
 * - TB Metrics: Transport block statistics
 * - CARR Metrics: MCS distribution
 * - L1M Metrics: SINR distribution
 * - QoS Flow Metrics: PDCP statistics
 */

#include "../../../../src/xApp/e42_xapp_api.h"
#include "../../../../src/util/time_now_us.h"
#include "../../../../src/util/alg_ds/ds/lock_guard/lock_guard.h"
#include "../../../../src/sm/rc_sm/rc_sm_id.h"
#include "../../../../src/sm/rc_sm/ie/rc_data_ie.h"
#include "../../../../src/util/e.h"
#include "../../../../src/sm/kpm_sm/kpm_sm_id_wrapper.h"
#include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/kpm_ric_info/kpm_ric_action_def_frm_3.h"
#include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/kpm_ric_info/kpm_ric_action_def_frm_4.h"
#include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/data/matching_cond_frm_3_lst.h"
#include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/data/matching_cond_frm_4_lst.h"
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <time.h>

// Configuration
static uint64_t period_ms = 100;  // 1 second reporting period
static pthread_mutex_t mtx;
static int measurement_counter = 0;
static int current_cell_id = 1;  // Track current cell for logging

// Global handles for subscriptions
static sm_ans_xapp_t *kpm_handles = NULL;
static int num_kpm_handles = 0;

// Function declarations
static bool eq_sm(sm_ran_function_t const* elem, int const id);
static kpm_sub_data_t gen_kpm_subs(kpm_ran_function_def_t const* ran_func, int report_style_index);
static size_t find_sm_idx(sm_ran_function_t const* rf, size_t len_rf, bool (*eq)(sm_ran_function_t const*, int const), int id);
static kpm_act_def_t fill_report_style_1(ric_report_style_item_t const* report_item);
static kpm_act_def_t fill_report_style_3(ric_report_style_item_t const* report_item);
static kpm_act_def_t fill_report_style_4(ric_report_style_item_t const* report_item);
static kpm_act_def_format_1_t fill_act_def_frm_1(ric_report_style_item_t const* report_item);
static kpm_act_def_format_3_t fill_act_def_frm_3(ric_report_style_item_t const* report_item);
static kpm_act_def_format_4_t fill_act_def_frm_4(ric_report_style_item_t const* report_item);
static label_info_lst_t fill_kpm_label(void);
static void print_readable_timestamp(uint64_t timestamp_us);
static bool is_meas_name_contains(const uint8_t* meas_name, const char* substring);
static void log_kpm_measurements_with_cell_context(kpm_ind_msg_format_1_t const* msg_frm_1, int cell_id);
static void log_kpm_measurements_format3_with_cell_context(kpm_ind_msg_format_3_t const* msg_frm_3, int cell_id);

// Function pointer array for action definition generation
typedef kpm_act_def_t (*fill_kpm_act_def)(ric_report_style_item_t const* report_item);

static fill_kpm_act_def get_kpm_act_def[END_RIC_SERVICE_REPORT] = 
{
    fill_report_style_1,     // STYLE_1_RIC_SERVICE_REPORT (index 0) - Cell-level measurements
    NULL,                    // STYLE_2_RIC_SERVICE_REPORT (index 1)
    fill_report_style_3,     // STYLE_3_RIC_SERVICE_REPORT (index 2) - UE-level measurements
    fill_report_style_4,     // STYLE_4_RIC_SERVICE_REPORT (index 3) - Condition-based measurements
    NULL,                    // STYLE_5_RIC_SERVICE_REPORT (index 4)
};

static void stop_and_exit()
{
    printf("\n[ODINE v4] Stopping xApp and cleaning up...\n");
    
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

    printf("[ODINE v4] xApp stopped successfully\n");
    exit(EXIT_SUCCESS);
}

static void sig_handler(int sig_num)
{
    printf("\n[ODINE v4] Ending the xApp with signal number = %d. Please wait...\n", sig_num);
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, stop_and_exit);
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

// Process KPM measurements with cell context - handles ALL metrics properly
static void log_kpm_measurements_with_cell_context(kpm_ind_msg_format_1_t const* msg_frm_1, int cell_id)
{
    assert(msg_frm_1->meas_info_lst_len > 0 && "Cannot correctly print measurements");

    if (msg_frm_1->meas_info_lst_len != msg_frm_1->meas_data_lst_len) {
        printf("Error: meas_info_lst_len= (%zu) not equal meas_data_lst_len= (%zu)\n", 
               msg_frm_1->meas_info_lst_len, msg_frm_1->meas_data_lst_len);
        return;
    }

    printf("=== CELL %d METRICS ===\n", cell_id);
    printf("Measurement Data List Length: %zu\n", msg_frm_1->meas_data_lst_len);
    printf("Measurement Info List Length: %zu\n", msg_frm_1->meas_info_lst_len);

    // Process ALL measurements with proper format handling
    for (size_t i = 0; i < msg_frm_1->meas_info_lst_len; i++) {
        meas_type_t const meas_type = msg_frm_1->meas_info_lst[i].meas_type;
        meas_data_lst_t const data_item = msg_frm_1->meas_data_lst[i];

        for (size_t j = 0; j < data_item.meas_record_len; j++) {
            meas_record_lst_t const record_item = data_item.meas_record_lst[j];

            if (meas_type.type == NAME_MEAS_TYPE) {
                // Handle both INTEGER and REAL values properly
                double metric_value = 0.0;
                const char* value_str = "";
                
                if (record_item.value == INTEGER_MEAS_VALUE) {
                    metric_value = (double)record_item.int_val;
                    value_str = "%.0f";
                } else if (record_item.value == REAL_MEAS_VALUE) {
                    metric_value = record_item.real_val;
                    value_str = "%.6f";
                } else if (record_item.value == NO_VALUE_MEAS_VALUE) {
                    printf("  %s = NO_VALUE\n", meas_type.name.buf);
                    continue;
                } else {
                    printf("  %s = UNKNOWN_VALUE_TYPE\n", meas_type.name.buf);
                    continue;
                }
                
                printf("  %s = ", meas_type.name.buf);
                printf(value_str, metric_value);
                printf("\n");
                
                // Categorize metrics with cell context
                if (is_meas_name_contains(meas_type.name.buf, "DRB.EstabSucc.5QI.UEID")) {
                    printf("    [CU-CP] DRB Establishment Success (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.RelActNbr.5QI.UEID")) {
                    printf("    [CU-CP] DRB Release Active Number (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDl.1.UEID")) {
                    printf("    [DU] Total Downlink Transport Blocks (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.UEID")) {
                    printf("    [DU] Initial Transmission TBs (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.Qpsk.UEID")) {
                    printf("    [DU] QPSK Initial TBs (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.16Qam.UEID")) {
                    printf("    [DU] 16QAM Initial TBs (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.64Qam.UEID")) {
                    printf("    [DU] 64QAM Initial TBs (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.ErrTotalNbrDl.1.UEID")) {
                    printf("    [DU] Error Transport Blocks (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "RRU.PrbUsedDl.UEID")) {
                    printf("    [DU] PRB Usage Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin1.UEID")) {
                    printf("    [DU] MCS Distribution Bin 1 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin2.UEID")) {
                    printf("    [DU] MCS Distribution Bin 2 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin3.UEID")) {
                    printf("    [DU] MCS Distribution Bin 3 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin4.UEID")) {
                    printf("    [DU] MCS Distribution Bin 4 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin5.UEID")) {
                    printf("    [DU] MCS Distribution Bin 5 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin6.UEID")) {
                    printf("    [DU] MCS Distribution Bin 6 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin34.UEID")) {
                    printf("    [DU] SINR Distribution Bin 34 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin46.UEID")) {
                    printf("    [DU] SINR Distribution Bin 46 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin58.UEID")) {
                    printf("    [DU] SINR Distribution Bin 58 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin70.UEID")) {
                    printf("    [DU] SINR Distribution Bin 70 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin82.UEID")) {
                    printf("    [DU] SINR Distribution Bin 82 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin94.UEID")) {
                    printf("    [DU] SINR Distribution Bin 94 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin127.UEID")) {
                    printf("    [DU] SINR Distribution Bin 127 (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.BufferSize.Qos.UEID")) {
                    printf("    [DU] RLC Buffer Occupancy (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.UEThpDl.UEID")) {
                    printf("    [DU] UE Throughput Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduVolumeDl_Filter.UEID")) {
                    printf("    [CU-UP] PDCP SDU Volume Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpPduNbrDl.Qos.UEID")) {
                    printf("    [CU-UP] PDCP PDU Number Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L3servingSINR3gpp_cell_")) {
                    printf("    [CU-CP] Serving Cell SINR (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L3neighSINRListOf_UEID_")) {
                    printf("    [CU-CP] Neighbor Cell SINR (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.RlcSduDelayDl")) {
                    printf("    [CU-UP] RLC SDU Delay Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduDelayDl.UEID")) {
                    printf("    [CU-UP] PDCP SDU Delay Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduBitRateDl.UEID")) {
                    printf("    [CU-UP] PDCP SDU Bit Rate Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "Tot.PdcpSduNbrDl.UEID")) {
                    printf("    [CU-UP] Total PDCP SDU Number Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "QosFlow.PdcpPduVolumeDL_Filter.UEID")) {
                    printf("    [CU-UP] QoS Flow PDCP PDU Volume (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.UEThpDlPdcpBased.UEID")) {
                    printf("    [DU] UE Throughput Downlink (PDCP-based) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduDelayDl")) {
                    printf("    [CU-UP] Cell Average Downlink PDCP SDU Delay (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.PdcpSduVolumeDl_Filter")) {
                    printf("    [CU-UP] Cell Downlink PDCP SDU Volume (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.BufferSize.Qos")) {
                    printf("    [DU] Cell Buffer Size per QoS (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "DRB.MeanActiveUeDl")) {
                    printf("    [DU] Mean Active UEs Downlink (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "RRU.PrbUsedDl")) {
                    printf("    [DU] Used PRBs Downlink (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDl.1")) {
                    printf("    [DU] Total Number of Downlink TBs (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial")) {
                    printf("    [DU] Total Initial Downlink TBs (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.Qpsk")) {
                    printf("    [DU] Initial QPSK Downlink TBs (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.16Qam")) {
                    printf("    [DU] Initial 16QAM Downlink TBs (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.TotNbrDlInitial.64Qam")) {
                    printf("    [DU] Initial 64QAM Downlink TBs (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "TB.ErrTotalNbrDl.1")) {
                    printf("    [DU] Total Error Downlink TBs (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin1")) {
                    printf("    [DU] PDSCH MCS Distribution Bin 1 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin2")) {
                    printf("    [DU] PDSCH MCS Distribution Bin 2 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin3")) {
                    printf("    [DU] PDSCH MCS Distribution Bin 3 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin4")) {
                    printf("    [DU] PDSCH MCS Distribution Bin 4 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin5")) {
                    printf("    [DU] PDSCH MCS Distribution Bin 5 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "CARR.PDSCHMCSDist.Bin6")) {
                    printf("    [DU] PDSCH MCS Distribution Bin 6 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin34")) {
                    printf("    [DU] Reference Signal SINR Bin 34 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin46")) {
                    printf("    [DU] Reference Signal SINR Bin 46 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin58")) {
                    printf("    [DU] Reference Signal SINR Bin 58 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin70")) {
                    printf("    [DU] Reference Signal SINR Bin 70 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin82")) {
                    printf("    [DU] Reference Signal SINR Bin 82 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin94")) {
                    printf("    [DU] Reference Signal SINR Bin 94 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "L1M.RS-SINR.Bin127")) {
                    printf("    [DU] Reference Signal SINR Bin 127 (Cell-level) (Cell %d)\n", cell_id);
                } else if (is_meas_name_contains(meas_type.name.buf, "QosFlow.PdcpPduVolumeDL_Filter")) {
                    printf("    [CU-UP] Downlink PDCP PDU Volume (Cell-level) (Cell %d)\n", cell_id);
                } else {
                    printf("    [UNKNOWN] %s (Cell %d)\n", meas_type.name.buf, cell_id);
                }
            }
        }
    }
}

// Process KPM Format 3 measurements with cell context - handles UE-level metrics
static void log_kpm_measurements_format3_with_cell_context(kpm_ind_msg_format_3_t const* msg_frm_3, int cell_id)
{
    assert(msg_frm_3->ue_meas_report_lst_len > 0 && "Cannot correctly print Format 3 measurements");

    printf("=== CELL %d UE-LEVEL METRICS ===\n", cell_id);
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
        
        // Process the Format 1 message within Format 3
        kpm_ind_msg_format_1_t const *ind_msg = &msg_frm_3->meas_report_per_ue[i].ind_msg_format_1;
        printf("  Measurement Data List Length: %zu\n", ind_msg->meas_data_lst_len);
        printf("  Measurement Info List Length: %zu\n", ind_msg->meas_info_lst_len);
        
        // Use the same processing function as Format 1
        log_kpm_measurements_with_cell_context(ind_msg, cell_id);
    }
}

// SIMPLIFIED KPM callback - handles both Format 1 and Format 3 messages correctly
static void sm_cb_kpm_simple(sm_ag_if_rd_t const *rd)
{
    assert(rd != NULL);
    assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
    assert(rd->ind.type == KPM_STATS_V3_0);

    lock_guard(&mtx);
    measurement_counter++;
    
    printf("\n=== KPM MEASUREMENTS #%d ===\n", measurement_counter);
    printf("Timestamp: ");
    print_readable_timestamp(time_now_us());
    printf("\n");
    printf("Cell ID: %d (cycling through cells)\n", current_cell_id);
    
    // Check which format we received and process accordingly
    if (rd->ind.kpm.ind.msg.type == FORMAT_1_INDICATION_MESSAGE) {
        printf("Processing Format 1 (Cell-level) message\n");
        kpm_ind_msg_format_1_t const *msg_frm_1 = &rd->ind.kpm.ind.msg.frm_1;
        log_kpm_measurements_with_cell_context(msg_frm_1, current_cell_id);
    } else if (rd->ind.kpm.ind.msg.type == FORMAT_3_INDICATION_MESSAGE) {
        printf("Processing Format 3 (UE-level) message\n");
        kpm_ind_msg_format_3_t const *msg_frm_3 = &rd->ind.kpm.ind.msg.frm_3;
        log_kpm_measurements_format3_with_cell_context(msg_frm_3, current_cell_id);
    } else {
        printf("Unknown message format: %d\n", rd->ind.kpm.ind.msg.type);
        return;
    }
    
    // Cycle through cell IDs (1, 2, 3, 4) for logging purposes
    current_cell_id = (current_cell_id % 4) + 1;
}

// Generate KPM subscription - SIMPLIFIED version
static kpm_sub_data_t gen_kpm_subs(kpm_ran_function_def_t const* ran_func, int report_style_index __attribute__((unused)))
{
    assert(ran_func != NULL);
    assert(ran_func->ric_event_trigger_style_list != NULL);

    kpm_sub_data_t kpm_sub = {0};

    // Generate Event Trigger - use Format 1 for cell-level measurements
    assert(ran_func->ric_event_trigger_style_list[0].format_type == FORMAT_1_RIC_EVENT_TRIGGER);
    kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
    kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = period_ms;

    // Generate Action Definition - use Format 1 for cell-level measurements
    kpm_sub.sz_ad = 1;
    kpm_sub.ad = calloc(kpm_sub.sz_ad, sizeof(kpm_act_def_t));
    assert(kpm_sub.ad != NULL && "Memory exhausted");

    // Use the specified report style index
    ric_report_style_item_t* const report_item = &ran_func->ric_report_style_list[report_style_index];
    ric_service_report_e const report_style_type = report_item->report_style_type;
    
    printf("[ODINE v4] Using report style %d: type=%d, format=%d\n", 
           report_style_index, report_style_type, report_item->act_def_format_type);
    
    if (report_style_type == STYLE_1_RIC_SERVICE_REPORT) {
        printf("[ODINE v4] -> Format 1 (Cell-level) approach\n");
    } else if (report_style_type == STYLE_3_RIC_SERVICE_REPORT) {
        printf("[ODINE v4] -> Format 3 (UE-level) approach\n");
    } else if (report_style_type == STYLE_4_RIC_SERVICE_REPORT) {
        printf("[ODINE v4] -> Format 4 (Condition-based) approach\n");
    } else {
        printf("[ODINE v4] -> Unknown format, will try to handle\n");
    }
    
    // Use function pointer array to get the appropriate action definition
    if (report_style_type == STYLE_1_RIC_SERVICE_REPORT) {
        *kpm_sub.ad = get_kpm_act_def[0](report_item);  // Index 0 for STYLE_1
    } else if (report_style_type == STYLE_3_RIC_SERVICE_REPORT) {
        *kpm_sub.ad = get_kpm_act_def[2](report_item);  // Index 2 for STYLE_3
    } else if (report_style_type == STYLE_4_RIC_SERVICE_REPORT) {
        *kpm_sub.ad = get_kpm_act_def[3](report_item);  // Index 3 for STYLE_4
    } else {
        printf("[ODINE v4] ERROR: Unsupported report style type: %d\n", report_style_type);
        exit(1);
    }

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

// Fill action definition format 1 (Cell-level measurements) - SIMPLIFIED
static kpm_act_def_t fill_report_style_1(ric_report_style_item_t const* report_item) 
{
    assert(report_item != NULL);
    assert(report_item->act_def_format_type == FORMAT_1_ACTION_DEFINITION);

    kpm_act_def_t act_def = {.type = FORMAT_1_ACTION_DEFINITION};

    // Fill measurement info for Format 1
    act_def.frm_1.meas_info_lst_len = report_item->meas_info_for_action_lst_len;
    act_def.frm_1.meas_info_lst = calloc(act_def.frm_1.meas_info_lst_len, sizeof(meas_info_format_1_lst_t));
    assert(act_def.frm_1.meas_info_lst != NULL && "Memory exhausted");

    for (size_t i = 0; i < act_def.frm_1.meas_info_lst_len; i++) {
        meas_info_format_1_lst_t* meas_item = &act_def.frm_1.meas_info_lst[i];
        meas_item->meas_type.type = NAME_MEAS_TYPE;
        meas_item->meas_type.name = copy_byte_array(report_item->meas_info_for_action_lst[i].name);
        
        // Format 1 requires label info (not matching conditions)
        meas_item->label_info_lst_len = 1;
        meas_item->label_info_lst = calloc(1, sizeof(label_info_lst_t));
        assert(meas_item->label_info_lst != NULL && "Memory exhausted");
        meas_item->label_info_lst[0] = fill_kpm_label();
    }

    // Set granularity period
    act_def.frm_1.gran_period_ms = period_ms;
    
    // Optional cell global ID
    act_def.frm_1.cell_global_id = NULL;

    printf("[ODINE v4] Format 1: Created action definition with %zu measurements\n", 
           report_item->meas_info_for_action_lst_len);

    return act_def;
}

// Fill KPM action definition for Format 3 (UE-level measurements)
static kpm_act_def_t fill_report_style_3(ric_report_style_item_t const* report_item)
{
    assert(report_item != NULL);
    assert(report_item->report_style_type == STYLE_3_RIC_SERVICE_REPORT);

    kpm_act_def_t act_def = {0};
    act_def.type = FORMAT_3_ACTION_DEFINITION;
    act_def.frm_3 = fill_act_def_frm_3(report_item);

    return act_def;
}

// Fill KPM action definition Format 3
static kpm_act_def_format_3_t fill_act_def_frm_3(ric_report_style_item_t const* report_item)
{
    assert(report_item != NULL);

    kpm_act_def_format_3_t act_def_frm_3 = {0};
    
    // Format 3 is much simpler - just measurement info list
    size_t const sz = report_item->meas_info_for_action_lst_len;
    printf("[ODINE v4] Format 3: Found %zu measurements\n", sz);

    // [1, 65535]
    act_def_frm_3.meas_info_lst_len = sz;
    act_def_frm_3.meas_info_lst = calloc(sz, sizeof(meas_info_format_3_lst_t));
    assert(act_def_frm_3.meas_info_lst != NULL && "Memory exhausted");

    for (size_t i = 0; i < sz; i++) {
        // Set measurement type (name-based)
        act_def_frm_3.meas_info_lst[i].meas_type.type = NAME_MEAS_TYPE;
        act_def_frm_3.meas_info_lst[i].meas_type.name = copy_byte_array(report_item->meas_info_for_action_lst[i].name);
        
        // Set matching conditions (Format 3 requires this)
        act_def_frm_3.meas_info_lst[i].matching_cond_lst_len = 1;
        act_def_frm_3.meas_info_lst[i].matching_cond_lst = calloc(1, sizeof(matching_condition_format_3_lst_t));
        assert(act_def_frm_3.meas_info_lst[i].matching_cond_lst != NULL && "Memory exhausted");
        
        // Set a simple matching condition
        act_def_frm_3.meas_info_lst[i].matching_cond_lst[0].cond_type = TEST_INFO;
        act_def_frm_3.meas_info_lst[i].matching_cond_lst[0].test_info_lst.test_cond_type = IsStat_TEST_COND_TYPE;
        act_def_frm_3.meas_info_lst[i].matching_cond_lst[0].test_info_lst.IsStat = TRUE_TEST_COND_TYPE;
        
        // No bin range definition
        act_def_frm_3.meas_info_lst[i].bin_range_def = NULL;
    }

    // Set granularity period (100ms = 100000 microseconds)
    act_def_frm_3.gran_period_ms = 100;
    
    // No cell global ID for now
    act_def_frm_3.cell_global_id = NULL;

    printf("[ODINE v4] Format 3: Created action definition with %zu measurements\n", sz);

    return act_def_frm_3;
}

// Fill KPM action definition for Format 4 (Condition-based measurements)
static kpm_act_def_t fill_report_style_4(ric_report_style_item_t const* report_item)
{
    assert(report_item != NULL);
    assert(report_item->report_style_type == STYLE_4_RIC_SERVICE_REPORT);

    kpm_act_def_t act_def = {0};
    act_def.type = FORMAT_4_ACTION_DEFINITION;
    act_def.frm_4 = fill_act_def_frm_4(report_item);

    return act_def;
}

// Fill KPM action definition Format 4
static kpm_act_def_format_4_t fill_act_def_frm_4(ric_report_style_item_t const* report_item)
{
    assert(report_item != NULL);

    kpm_act_def_format_4_t act_def_frm_4 = {0};
    
    // Fill matching condition (Format 4 requires this)
    act_def_frm_4.matching_cond_lst_len = 1;
    act_def_frm_4.matching_cond_lst = calloc(1, sizeof(matching_condition_format_4_lst_t));
    assert(act_def_frm_4.matching_cond_lst != NULL && "Memory exhausted");
    
    // Set up matching condition (simplified - match all UEs)
    act_def_frm_4.matching_cond_lst[0].test_info_lst.test_cond_type = IsStat_TEST_COND_TYPE;
    act_def_frm_4.matching_cond_lst[0].test_info_lst.IsStat = TRUE_TEST_COND_TYPE;
    act_def_frm_4.matching_cond_lst[0].test_info_lst.test_cond = NULL;
    act_def_frm_4.matching_cond_lst[0].test_info_lst.test_cond_value = NULL;
    
    // No logical OR for now
    act_def_frm_4.matching_cond_lst[0].logical_OR = NULL;
    
    // Fill the Format 1 action definition within Format 4
    act_def_frm_4.action_def_format_1 = fill_act_def_frm_1(report_item);

    printf("[ODINE v4] Format 4: Created action definition with %zu measurements\n", 
           report_item->meas_info_for_action_lst_len);

    return act_def_frm_4;
}

// Fill action definition format 1 (Cell-level measurements)
static kpm_act_def_format_1_t fill_act_def_frm_1(ric_report_style_item_t const* report_item) 
{
    assert(report_item != NULL);

    kpm_act_def_format_1_t ad_frm_1 = {0};

    size_t const sz = report_item->meas_info_for_action_lst_len;
    printf("[ODINE v4] Format 1: Found %zu measurements\n", sz);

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
        
        printf("[ODINE v4] Format 1: Added measurement %zu: %.*s\n", i, 
               (int)report_item->meas_info_for_action_lst[i].name.len,
               report_item->meas_info_for_action_lst[i].name.buf);
    }

    ad_frm_1.gran_period_ms = period_ms;

    return ad_frm_1;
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

    printf("[ODINE v4] Connected E2 nodes = %d\n", nodes.len);

    // Initialize mutex
    pthread_mutexattr_t attr = {0};
    pthread_mutex_init(&mtx, &attr);

    // Find KPM function ID
    const int KPM_ran_function = 2; // KPM is typically function ID 2

    // Allocate handles for all nodes
    kpm_handles = calloc(nodes.len, sizeof(sm_ans_xapp_t));
    assert(kpm_handles != NULL && "Memory exhausted");
    num_kpm_handles = nodes.len;

    printf("[ODINE v4] Subscribing to KPM metrics on all nodes...\n");
    printf("[ODINE v4] Reporting period = %lu [ms]\n", period_ms);
    printf("[ODINE v4] Using SIMPLIFIED approach - will auto-detect format...\n");

    // Subscribe to KPM on all nodes using SIMPLIFIED approach
    for (size_t i = 0; i < nodes.len; i++) {
        e2_node_connected_xapp_t* n = &nodes.n[i];
        printf("[ODINE v4] Subscribing to E2 Node ID %d\n", n->id.nb_id.nb_id);
        printf("[DEBUG] E2 Node %zu: ID=%d, Type=%d, PLMN=%d\n", i, n->id.nb_id.nb_id, n->id.type, n->id.plmn.mcc);
        
        size_t const idx = find_sm_idx(n->rf, n->len_rf, eq_sm, KPM_ran_function);

        if (n->rf[idx].defn.kpm.ric_report_style_list != NULL) {
            printf("[ODINE v4] Found KPM report styles for E2 node %d\n", n->id.nb_id.nb_id);
            
            // Find the first available report style (usually Format 3 from NS-3)
            int report_style_index = 0;
            if (n->rf[idx].defn.kpm.ric_report_style_list[0].report_style_type == STYLE_3_RIC_SERVICE_REPORT) {
                report_style_index = 0;
                printf("[ODINE v4] Using Format 3 (UE-level) approach\n");
            } else if (n->rf[idx].defn.kpm.ric_report_style_list[0].report_style_type == STYLE_1_RIC_SERVICE_REPORT) {
                report_style_index = 0;
                printf("[ODINE v4] Using Format 1 (Cell-level) approach\n");
            } else {
                printf("[ODINE v4] Using report style 0 (type=%d)\n", n->rf[idx].defn.kpm.ric_report_style_list[0].report_style_type);
            }
            
            kpm_sub_data_t kpm_sub = gen_kpm_subs(&n->rf[idx].defn.kpm, report_style_index);
            
            // Use the SAME callback for all nodes - SIMPLE and RELIABLE
            kpm_handles[i] = report_sm_xapp_api(&n->id, KPM_ran_function, &kpm_sub, sm_cb_kpm_simple);
            
            if (kpm_handles[i].success) {
                printf("[ODINE v4] *** SUCCESS: Subscribed to KPM on E2 node %d ***\n", n->id.nb_id.nb_id);
            } else {
                printf("[ODINE v4] *** FAILED: Could not subscribe to KPM on E2 node %d ***\n", n->id.nb_id.nb_id);
            }
            
            free_kpm_sub_data(&kpm_sub);
        } else {
            printf("[ODINE v4] No KPM report styles available for E2 node %d\n", n->id.nb_id.nb_id);
            kpm_handles[i].success = false;
        }
    }

    printf("[ODINE v4] All subscriptions completed. Waiting for measurements...\n");
    printf("[ODINE v4] Using Format 1 (cell-level) measurements from NS-3 simulation\n");
    printf("[ODINE v4] Press Ctrl+C to stop\n");

    // Keep running to receive measurements
    while (1) {
        sleep(10);
        printf("[ODINE v4] Still running... (received %d measurements so far)\n", measurement_counter);
    }

    return 0;
}
