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
 * ODINE xApp v5 - NS3 File-based Metrics Collection and CSV Export
 * 
 * This xApp reads metrics from NS3 simulation txt files and exports them
 * to CSV files synchronized to 100ms simulation time intervals.
 * 
 * Features:
 * 1. Reads cu-cp, cu-up, and du cell files (cells 2-5) from NS3 simulation
 * 2. Converts NS3 timestamps to simulation time (0.100s, 0.200s, etc.)
 * 3. Fuses metrics from CU-CP, CU-UP, and DU sources per UE per time interval
 * 4. Exports fused metrics to CSV files for analysis
 * 5. Uses 100ms callback mechanism similar to KPM subscription
 * 
 * File Structure:
 * - cu-cp-cell-X.txt: L3 serving/neighbor SINR, UE context
 * - cu-up-cell-X.txt: PDCP metrics, throughput, latency
 * - du-cell-X.txt: PRB usage, MCS distribution, SINR bins
 */

 #include "../../../../src/xApp/e42_xapp_api.h"
 #include "../../../../src/util/time_now_us.h"
 #include "../../../../src/util/alg_ds/ds/lock_guard/lock_guard.h"
 #include "../../../../src/sm/rc_sm/rc_sm_id.h"
 #include "../../../../src/sm/rc_sm/ie/rc_data_ie.h"
 #include "../../../../src/util/e.h"
 #include <stdlib.h>
 #include <stdio.h>
 #include <time.h>
 #include <unistd.h>
 #include <pthread.h>
 #include <signal.h>
 #include <string.h>
 #include <math.h>
 
 // KPM includes for subscription and action definitions
 #include "../../../../src/sm/kpm_sm/kpm_sm_id_wrapper.h"
 #include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/kpm_ric_info/kpm_ric_action_def_frm_3.h"
 #include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/kpm_ric_info/kpm_ric_action_def_frm_4.h"
 #include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/data/matching_cond_frm_3_lst.h"
 #include "../../../../src/sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/data/matching_cond_frm_4_lst.h"
 
// Configuration
#define MAX_CELLS 5
#define MAX_UES 100
#define MAX_NEIGHBORS 8
#define MAX_LINE_LENGTH 2048
#define CSV_OUTPUT_DIR "/celtic/oran_native/ns3_outputs"
#define SIMULATION_TIME_STEP_MS 100
#define KPM_RAN_FUNCTION_ID 2
// Network parameters files (per cell)
static FILE* network_params_files[MAX_CELLS + 1];
static char network_params_filenames[MAX_CELLS + 1][256];
#define NS3_GNBS_FILE "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/gnbs.txt"
#define NS3_UE_POSITION_FILE "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/ue_position.txt"
 // File paths for NS3 simulation data
 static const char* cu_cp_files[MAX_CELLS + 1] = {
     NULL,  // Cell 0 - unused
     NULL,  // Cell 1 (LTE) - no data
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-cp-cell-2.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-cp-cell-3.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-cp-cell-4.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-cp-cell-5.txt"
 };
 static const char* cu_up_files[MAX_CELLS + 1] = {
     NULL,  // Cell 0 - unused
     NULL,  // Cell 1 (LTE) - no data
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-up-cell-2.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-up-cell-3.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-up-cell-4.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/cu-up-cell-5.txt"
 };
 static const char* du_files[MAX_CELLS + 1] = {
     NULL,  // Cell 0 - unused
     NULL,  // Cell 1 (LTE) - no data
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/du-cell-2.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/du-cell-3.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/du-cell-4.txt",
    "/celtic/oran_native/ns-O-RAN-flexric/mmwave-LENA-oran/du-cell-5.txt"
 };

 
 // Data structures
 typedef struct {
     uint64_t timestamp;
     char ue_imsi[16];
     int num_active_ues;
     int num_drb;
     int num_drb_released;
     int serving_cell_id;
     int ue_imsi_int;
     double serving_sinr;
     double serving_sinr_3gpp;
     int neighbor_ids[MAX_NEIGHBORS];
     double neighbor_sinrs[MAX_NEIGHBORS];
     double neighbor_sinrs_3gpp[MAX_NEIGHBORS];
     int num_neighbors;
 } cu_cp_data_t;
 
 typedef struct {
     uint64_t timestamp;
     char ue_imsi[16];
     double pdcp_delay_dl;
     double pdcp_bytes_ul;
     double pdcp_bytes_dl;
     double pdcp_volume_dl;
     int pdcp_packets_dl;
     double pdcp_throughput;
     double pdcp_latency;
     double qos_flow_volume_dl;
     int pdcp_pdu_packets;
 } cu_up_data_t;
 
 typedef struct {
     uint64_t timestamp;
     char ue_imsi[16];
     int plm_id;
     int nr_cell_id;
     int dl_available_prbs;
     int ul_available_prbs;
     int qci;
     int dl_prb_usage;
     int ul_prb_usage;
     int tb_tot_nbr_dl;
     int tb_tot_nbr_dl_initial;
     int tb_qpsk;
     int tb_16qam;
     int tb_64qam;
     int rru_prb_used_dl;
     int tb_err_total_dl;
     double qos_flow_volume_dl;
     int mcs_dist[6];  // Bins 1-6
     int sinr_bins[7]; // Bins 34,46,58,70,82,94,127
     double drb_buffer_size;
     double mean_active_ue_dl;
     // Per-UE metrics (same structure but with .UEID suffix)
     int tb_tot_nbr_dl_ueid;
     int tb_tot_nbr_dl_initial_ueid;
     int tb_qpsk_ueid;
     int tb_16qam_ueid;
     int tb_64qam_ueid;
     int tb_err_total_dl_ueid;
     double qos_flow_volume_dl_ueid;
     int rru_prb_used_dl_ueid;
     int mcs_dist_ueid[6];
     int sinr_bins_ueid[7];
     double drb_buffer_size_ueid;
     double ue_thp_dl;
     double ue_thp_dl_pdcp;
 } du_data_t;
 
typedef struct {
    uint64_t timestamp;
    double sim_time_s;
    int cell_id;
    char ue_imsi[16];
    cu_cp_data_t cu_cp;
    cu_up_data_t cu_up;
    du_data_t du;
    bool has_cu_cp;
    bool has_cu_up;
    bool has_du;
} fused_metrics_t;

// Network-wide aggregated parameters
typedef struct {
    uint64_t timestamp;
    double sim_time_s;
    int total_active_ues;
    double avg_latency_ms;
    double max_latency_ms;
    double min_latency_ms;
    double avg_throughput_mbps;
    double total_throughput_mbps;
    double avg_sinr_db;
    double min_sinr_db;
    double max_sinr_db;
    int total_prb_usage_dl;
    int total_prb_available_dl;
    double prb_utilization_percent;
    double packet_loss_rate_percent;
    int handover_count;
    double energy_consumption_total_j;
    double energy_consumption_max_j;
    int cells_active;
    int cells_energy_saving;
    double avg_buffer_size_kb;
    double max_buffer_size_kb;
} network_params_t;
 
// Global variables
static pthread_mutex_t mtx;
static uint64_t base_timestamp = 0;
static int current_tick = 0;
static FILE* csv_output_files[MAX_CELLS + 1]; // +1 to accommodate cell_id 5
static char csv_filenames[MAX_CELLS + 1][256];
// RIC-driven timing base (collectStartTime in microseconds)
static uint64_t base_collect_us = 0;
static int last_processed_tick = -1;

// Cache for last tick's data (for network parameter aggregation)
typedef struct {
    cu_cp_data_t cp_rows[512];
    cu_up_data_t up_rows[512];
    du_data_t du_rows[512];
    int cp_count;
    int up_count;
    int du_count;
} tick_data_cache_t;

static tick_data_cache_t tick_cache[MAX_CELLS + 1];
 
// Function declarations
static void create_csv_output_directory(void);
static void clean_csv_files(void);
static void open_csv_files(void);
static void close_csv_files(void);
static void write_csv_headers(void);
static uint64_t parse_timestamp(const char* timestamp_str);
static double timestamp_to_sim_time(uint64_t timestamp);
static int parse_cu_cp_line(const char* line, cu_cp_data_t* data);
static int parse_cu_up_line(const char* line, cu_up_data_t* data);
static int parse_du_line(const char* line, du_data_t* data);
static void read_and_fuse_metrics_for_tick(int tick);
static void export_metrics_to_csv(const fused_metrics_t* metrics);
static void signal_handler(int sig);
static void cleanup_and_exit(void);
// Network parameters functions
static void aggregate_network_parameters(int cell_id, int tick_idx, network_params_t* params);
static int read_gnbs_energy_data(int cell_id, uint64_t target_timestamp, double* total_energy, double* max_energy, int* active_cells, int* es_cells);
static int read_ue_count_for_cell(int cell_id, uint64_t target_timestamp);
static void write_network_parameters(int cell_id, const network_params_t* params);
static void init_network_params_files(void);
static void close_network_params_files(void);
 // Forward decls for incremental per-file scanning
 static int read_all_records_for_cell_tick(int cell_id, int tick_idx);
 // KPM subscription helpers
 static bool eq_sm(sm_ran_function_t const* elem, int const id);
 static size_t find_sm_idx(sm_ran_function_t const* rf, size_t len_rf, bool (*eq)(sm_ran_function_t const*, int const), int id);
 static kpm_sub_data_t gen_kpm_subs(kpm_ran_function_def_t const* ran_func, int report_style_index);
 static kpm_act_def_t fill_report_style_1(ric_report_style_item_t const* report_item);
 static label_info_lst_t fill_kpm_label(void);
static void sm_cb_kpm(sm_ag_if_rd_t const* rd);

// ===== Minimal non-intrusive E2 setup: subscribe KPM, probe RC (dummy) =====
static void setup_dummy_kpm_and_rc(void)
{
    fr_args_t args = init_fr_args(0, NULL);
    init_xapp_api(&args);
    usleep(200000);

    e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
    if (nodes.len == 0) {
        printf("No E2 nodes connected; skipping dummy KPM/RC setup\n");
        return;
    }

    // KPM subscribe with no-op callback
    for (size_t i = 0; i < nodes.len; ++i) {
        e2_node_connected_xapp_t* n = &nodes.n[i];
        size_t const idx = find_sm_idx(n->rf, n->len_rf, eq_sm, KPM_RAN_FUNCTION_ID);
        if (idx < n->len_rf && n->rf[idx].defn.kpm.ric_report_style_list != NULL) {
            // Use first report style (index 0) and our silent callback sm_cb_kpm
            kpm_sub_data_t kpm_sub = gen_kpm_subs(&n->rf[idx].defn.kpm, 0);
            sm_ans_xapp_t h = report_sm_xapp_api(&n->id, KPM_RAN_FUNCTION_ID, &kpm_sub, sm_cb_kpm);
            if (h.success) {
                printf("Dummy KPM subscription established to node %zu\n", i);
            }
            free_kpm_sub_data(&kpm_sub);
        }
    }

    // Probe RC availability (no control sent)
    int const RC_RAN_FUNCTION_ID = 3;
    for (size_t i = 0; i < nodes.len; ++i) {
        e2_node_connected_xapp_t* n = &nodes.n[i];
        size_t const idx = find_sm_idx(n->rf, n->len_rf, eq_sm, RC_RAN_FUNCTION_ID);
        if (idx < n->len_rf && n->rf[idx].defn.type == RC_RAN_FUNC_DEF_E) {
            printf("RC function available on node %zu (dummy mode, no control sent)\n", i);
        }
    }
}
 
 // KPM indication callback (RIC-driven 100ms clock)
 static void sm_cb_kpm(sm_ag_if_rd_t const* rd)
 {
     // Polling mode: ignore RIC indications
     (void)rd;
     return;
 }
 
 // ===== Incremental per-file scanning (read all rows at a target timestamp) =====
 typedef struct {
     const char* path;
     FILE* fp;
     long offset;
     uint64_t base_ts;
     int initialized;
 } file_reader_t;
 
 static file_reader_t cp_reader[6]; // index by cell_id (2..5)
 static file_reader_t up_reader[6];
 static file_reader_t du_reader[6];
 
 static void init_reader_for_cell(int cell_id)
 {
     if (cell_id < 2 || cell_id > 5) return;
     file_reader_t* rcp = &cp_reader[cell_id];
     file_reader_t* rup = &up_reader[cell_id];
     file_reader_t* rdu = &du_reader[cell_id];
 
     rcp->path = cu_cp_files[cell_id];
     rup->path = cu_up_files[cell_id];
     rdu->path = du_files[cell_id];
 
     file_reader_t* readers[3] = { rcp, rup, rdu };
     for (int i = 0; i < 3; i++) {
         file_reader_t* fr = readers[i];
         if (fr->path == NULL || fr->initialized) continue;
         fr->fp = fopen(fr->path, "r");
         if (fr->fp == NULL) { continue; }
         char line[MAX_LINE_LENGTH];
         // Skip header
         if (fgets(line, sizeof(line), fr->fp) == NULL) { fclose(fr->fp); fr->fp=NULL; continue; }
         long after_header = ftell(fr->fp);
         // Read one row to capture base_ts
         uint64_t ts = 0;
         if (fgets(line, sizeof(line), fr->fp) != NULL) {
             if (i == 0) { cu_cp_data_t d; if (parse_cu_cp_line(line, &d)) ts = d.timestamp; }
             else if (i == 1) { cu_up_data_t d; if (parse_cu_up_line(line, &d)) ts = d.timestamp; }
             else { du_data_t d; if (parse_du_line(line, &d)) ts = d.timestamp; }
         }
         if (ts != 0) fr->base_ts = ts;
         // Rewind to after header to re-process first data row in scans
         fseek(fr->fp, after_header, SEEK_SET);
         fr->offset = after_header;
         fr->initialized = 1;
     }
 }
 
 static int scan_reader_at_ts(file_reader_t* fr, uint64_t target_ts,
                              cu_cp_data_t* cp_buf, int* cp_n,
                              cu_up_data_t* up_buf, int* up_n,
                              du_data_t* du_buf, int* du_n)
 {
     if (fr == NULL || fr->fp == NULL) return 0;
     char line[MAX_LINE_LENGTH];
     int appended = 0;
     fseek(fr->fp, fr->offset, SEEK_SET);
     while (fgets(line, sizeof(line), fr->fp) != NULL) {
         uint64_t ts = 0;
         if (cp_buf) { cu_cp_data_t d; if (parse_cu_cp_line(line, &d)) ts = d.timestamp; else continue; }
         if (up_buf) { cu_up_data_t d; if (parse_cu_up_line(line, &d)) ts = d.timestamp; else continue; }
         if (du_buf) { du_data_t d; if (parse_du_line(line, &d)) ts = d.timestamp; else continue; }
 
         if (ts > target_ts) { fr->offset = ftell(fr->fp) - (long)strlen(line); break; }
         if (ts == target_ts) {
             if (cp_buf) { cu_cp_data_t d; parse_cu_cp_line(line, &d); cp_buf[(*cp_n)++] = d; appended++; }
             if (up_buf) { cu_up_data_t d; parse_cu_up_line(line, &d); up_buf[(*up_n)++] = d; appended++; }
             if (du_buf) { du_data_t d; parse_du_line(line, &d); du_buf[(*du_n)++] = d; appended++; }
             fr->offset = ftell(fr->fp);
             continue;
         }
         fr->offset = ftell(fr->fp); // ts < target_ts, keep catching up
     }
     return appended;
 }
 
static int read_all_records_for_cell_tick(int cell_id, int tick_idx)
{
    if (cell_id < 2 || cell_id > 5) return 0;
    uint64_t target_ts = base_timestamp + (uint64_t)tick_idx * SIMULATION_TIME_STEP_MS;
    init_reader_for_cell(cell_id);

    cu_cp_data_t cp_rows[512]; int cp_n = 0;
    cu_up_data_t up_rows[512]; int up_n = 0;
    du_data_t du_rows[512]; int du_n = 0;

    if (cp_reader[cell_id].fp) scan_reader_at_ts(&cp_reader[cell_id], target_ts, cp_rows, &cp_n, NULL, NULL, NULL, NULL);
    if (up_reader[cell_id].fp) scan_reader_at_ts(&up_reader[cell_id], target_ts, NULL, NULL, up_rows, &up_n, NULL, NULL);
    if (du_reader[cell_id].fp) scan_reader_at_ts(&du_reader[cell_id], target_ts, NULL, NULL, NULL, NULL, du_rows, &du_n);

    // Cache the data for network parameters aggregation
    tick_cache[cell_id].cp_count = cp_n;
    tick_cache[cell_id].up_count = up_n;
    tick_cache[cell_id].du_count = du_n;
    memcpy(tick_cache[cell_id].cp_rows, cp_rows, cp_n * sizeof(cu_cp_data_t));
    memcpy(tick_cache[cell_id].up_rows, up_rows, up_n * sizeof(cu_up_data_t));
    memcpy(tick_cache[cell_id].du_rows, du_rows, du_n * sizeof(du_data_t));

    // Emit per-UE fused rows, matching by ue_imsi
    for (int i = 0; i < cp_n; i++) {
         fused_metrics_t m = (fused_metrics_t){0};
         m.timestamp = target_ts; m.sim_time_s = timestamp_to_sim_time(target_ts); m.cell_id = cell_id; m.has_cu_cp = true; m.cu_cp = cp_rows[i];
         snprintf(m.ue_imsi, sizeof(m.ue_imsi), "%s", cp_rows[i].ue_imsi);
         for (int j = 0; j < up_n; j++) if (strncmp(up_rows[j].ue_imsi, m.ue_imsi, sizeof(m.ue_imsi)) == 0) { m.cu_up = up_rows[j]; m.has_cu_up = true; break; }
         for (int j = 0; j < du_n; j++) if (strncmp(du_rows[j].ue_imsi, m.ue_imsi, sizeof(m.ue_imsi)) == 0) { m.du = du_rows[j]; m.has_du = true; break; }
         export_metrics_to_csv(&m);
     }
     for (int j = 0; j < up_n; j++) {
         int found = 0; for (int i = 0; i < cp_n; i++) if (strncmp(up_rows[j].ue_imsi, cp_rows[i].ue_imsi, sizeof(up_rows[j].ue_imsi)) == 0) { found = 1; break; }
         if (!found) { fused_metrics_t m = (fused_metrics_t){0}; m.timestamp = target_ts; m.sim_time_s = timestamp_to_sim_time(target_ts); m.cell_id = cell_id; m.has_cu_up = true; m.cu_up = up_rows[j]; snprintf(m.ue_imsi, sizeof(m.ue_imsi), "%s", up_rows[j].ue_imsi); export_metrics_to_csv(&m); }
     }
     for (int j = 0; j < du_n; j++) {
         int found = 0; for (int i = 0; i < cp_n; i++) if (strncmp(du_rows[j].ue_imsi, cp_rows[i].ue_imsi, sizeof(du_rows[j].ue_imsi)) == 0) { found = 1; break; }
         if (!found) { fused_metrics_t m = (fused_metrics_t){0}; m.timestamp = target_ts; m.sim_time_s = timestamp_to_sim_time(target_ts); m.cell_id = cell_id; m.has_du = true; m.du = du_rows[j]; snprintf(m.ue_imsi, sizeof(m.ue_imsi), "%s", du_rows[j].ue_imsi); export_metrics_to_csv(&m); }
     }
     return cp_n + up_n + du_n;
 }
 
 // ===== KPM subscription helpers (minimal, cell-level) =====
 static bool eq_sm(sm_ran_function_t const* elem, int const id)
 {
     return elem->id == id;
 }
 
 static size_t find_sm_idx(sm_ran_function_t const* rf, size_t len_rf, bool (*eq)(sm_ran_function_t const*, int const), int id)
 {
     for (size_t i = 0; i < len_rf; i++) {
         if (eq(&rf[i], id)) return i;
     }
     return len_rf;
 }
 
 static label_info_lst_t fill_kpm_label(void)
 {
     label_info_lst_t label_item = (label_info_lst_t){0};
     label_item.noLabel = calloc(1, sizeof(enum_value_e));
     assert(label_item.noLabel != NULL);
     *label_item.noLabel = TRUE_ENUM_VALUE;
     return label_item;
 }
 
 static kpm_act_def_t fill_report_style_1(ric_report_style_item_t const* report_item)
 {
     kpm_act_def_t act_def = (kpm_act_def_t){ .type = FORMAT_1_ACTION_DEFINITION };
     act_def.frm_1.gran_period_ms = SIMULATION_TIME_STEP_MS;
 
     size_t const sz = report_item->meas_info_for_action_lst_len;
     act_def.frm_1.meas_info_lst_len = sz;
     act_def.frm_1.meas_info_lst = calloc(sz, sizeof(meas_info_format_1_lst_t));
     assert(act_def.frm_1.meas_info_lst != NULL);
     for (size_t i = 0; i < sz; i++) {
         meas_info_format_1_lst_t* meas_item = &act_def.frm_1.meas_info_lst[i];
         meas_item->meas_type.type = NAME_MEAS_TYPE;
         meas_item->meas_type.name = copy_byte_array(report_item->meas_info_for_action_lst[i].name);
         meas_item->label_info_lst_len = 1;
         meas_item->label_info_lst = calloc(1, sizeof(label_info_lst_t));
         assert(meas_item->label_info_lst != NULL);
         meas_item->label_info_lst[0] = fill_kpm_label();
     }
     act_def.frm_1.cell_global_id = NULL;
     return act_def;
 }
 
 static kpm_sub_data_t gen_kpm_subs(kpm_ran_function_def_t const* ran_func, int report_style_index)
 {
     kpm_sub_data_t kpm_sub = (kpm_sub_data_t){0};
     // Event trigger format 1
     kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
     kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = SIMULATION_TIME_STEP_MS;
     // Single action
     kpm_sub.sz_ad = 1;
     kpm_sub.ad = calloc(1, sizeof(kpm_act_def_t));
     assert(kpm_sub.ad != NULL);
     ric_report_style_item_t const* report_item = &ran_func->ric_report_style_list[report_style_index];
     *kpm_sub.ad = fill_report_style_1(report_item);
     return kpm_sub;
 }
 
 // Create output directory for CSV files
 static void create_csv_output_directory(void) {
     char cmd[512];
     snprintf(cmd, sizeof(cmd), "mkdir -p %s", CSV_OUTPUT_DIR);
     system(cmd);
     printf("Created CSV output directory: %s\n", CSV_OUTPUT_DIR);
 }

// Remove existing CSV files so we start fresh with new headers
static void clean_csv_files(void) {
    for (int cell_id = 2; cell_id <= 5; cell_id++) {
        char path[256];
        snprintf(path, sizeof(path), "%s/cell_%d_metrics.csv", CSV_OUTPUT_DIR, cell_id);
        if (remove(path) == 0) {
            printf("Removed old CSV file: %s\n", path);
        } else {
            // It's okay if the file does not exist yet
        }
    }
}
 
 // Open CSV output files for each cell
 static void open_csv_files(void) {
    for (int cell_id = 2; cell_id <= 5; cell_id++) {
         snprintf(csv_filenames[cell_id], sizeof(csv_filenames[cell_id]), 
                 "%s/cell_%d_metrics.csv", CSV_OUTPUT_DIR, cell_id);
         
         // Open in append+read to preserve existing data across runs and ensure file exists immediately
         csv_output_files[cell_id] = fopen(csv_filenames[cell_id], "a+");
         if (csv_output_files[cell_id] == NULL) {
             printf("Error: Could not open CSV file for cell %d\n", cell_id);
             exit(1);
         }
 
         // Line-buffered mode so each newline flushes automatically
         setvbuf(csv_output_files[cell_id], NULL, _IOLBF, 0);
 
         // If file is empty, write header once
         fseek(csv_output_files[cell_id], 0, SEEK_END);
         long sz = ftell(csv_output_files[cell_id]);
        if (sz == 0) {
            const char* header =
                "sim_time_s,timestamp,cell_id,ueImsiComplete,"\
                "cu_cp_numActiveUes,cu_cp_numDrb,cu_cp_numDrbReleased,cu_cp_servingCellId,cu_cp_servingSinr,cu_cp_servingSinr3gpp,"\
                "cu_cp_L3_neigh_id_1,cu_cp_L3_neigh_sinr_1,cu_cp_L3_neigh_sinr_3gpp_1,"\
                "cu_cp_L3_neigh_id_2,cu_cp_L3_neigh_sinr_2,cu_cp_L3_neigh_sinr_3gpp_2,"\
                "cu_cp_L3_neigh_id_3,cu_cp_L3_neigh_sinr_3,cu_cp_L3_neigh_sinr_3gpp_3,"\
                "cu_cp_L3_neigh_id_4,cu_cp_L3_neigh_sinr_4,cu_cp_L3_neigh_sinr_3gpp_4,"\
                "cu_cp_L3_neigh_id_5,cu_cp_L3_neigh_sinr_5,cu_cp_L3_neigh_sinr_3gpp_5,"\
                "cu_cp_L3_neigh_id_6,cu_cp_L3_neigh_sinr_6,cu_cp_L3_neigh_sinr_3gpp_6,"\
                "cu_cp_L3_neigh_id_7,cu_cp_L3_neigh_sinr_7,cu_cp_L3_neigh_sinr_3gpp_7,"\
                "cu_cp_L3_neigh_id_8,cu_cp_L3_neigh_sinr_8,cu_cp_L3_neigh_sinr_3gpp_8,"\
                "cu_up_cellAverageLatency,cu_up_m_pDCPBytesUL,cu_up_m_pDCPBytesDL,cu_up_txBytes,cu_up_txDlPackets,cu_up_pdcpThroughput,cu_up_pdcpLatency,cu_up_txPdcpPduBytesNrRlc,cu_up_txPdcpPduNrRlc,"\
                "du_plmId,du_nrCellId,du_dlAvailablePrbs,du_ulAvailablePrbs,du_qci,du_dlPrbUsage,du_ulPrbUsage,"\
                "du_TB_TotNbrDl_1,du_TB_TotNbrDlInitial,du_TB_TotNbrDlInitial_Qpsk,du_TB_TotNbrDlInitial_16Qam,du_TB_TotNbrDlInitial_64Qam,du_RRU_PrbUsedDl,du_TB_ErrTotalNbrDl_1,du_QosFlow_PdcpPduVolumeDL_Filter,"\
                "du_CARR_PDSCHMCSDist_Bin1,du_CARR_PDSCHMCSDist_Bin2,du_CARR_PDSCHMCSDist_Bin3,du_CARR_PDSCHMCSDist_Bin4,du_CARR_PDSCHMCSDist_Bin5,du_CARR_PDSCHMCSDist_Bin6,"\
                "du_L1M_RS_SINR_Bin34,du_L1M_RS_SINR_Bin46,du_L1M_RS_SINR_Bin58,du_L1M_RS_SINR_Bin70,du_L1M_RS_SINR_Bin82,du_L1M_RS_SINR_Bin94,du_L1M_RS_SINR_Bin127,"\
                "du_DRB_BufferSize_Qos,du_DRB_MeanActiveUeDl,"\
                "du_TB_TotNbrDl_1_UEID,du_TB_TotNbrDlInitial_UEID,du_TB_TotNbrDlInitial_Qpsk_UEID,du_TB_TotNbrDlInitial_16Qam_UEID,du_TB_TotNbrDlInitial_64Qam_UEID,du_TB_ErrTotalNbrDl_1_UEID,"\
                "du_QosFlow_PdcpPduVolumeDL_Filter_UEID,du_RRU_PrbUsedDl_UEID,du_CARR_PDSCHMCSDist_Bin1_UEID,du_CARR_PDSCHMCSDist_Bin2_UEID,du_CARR_PDSCHMCSDist_Bin3_UEID,du_CARR_PDSCHMCSDist_Bin4_UEID,du_CARR_PDSCHMCSDist_Bin5_UEID,du_CARR_PDSCHMCSDist_Bin6_UEID,"\
                "du_L1M_RS_SINR_Bin34_UEID,du_L1M_RS_SINR_Bin46_UEID,du_L1M_RS_SINR_Bin58_UEID,du_L1M_RS_SINR_Bin70_UEID,du_L1M_RS_SINR_Bin82_UEID,du_L1M_RS_SINR_Bin94_UEID,du_L1M_RS_SINR_Bin127_UEID,"\
                "du_DRB_BufferSize_Qos_UEID,du_DRB_UEThpDl_UEID,du_DRB_UEThpDlPdcpBased_UEID\n";
            fprintf(csv_output_files[cell_id], "%s", header);
            fflush(csv_output_files[cell_id]);
        }
 
         printf("Opened CSV file: %s\n", csv_filenames[cell_id]);
     }
 }
 
 // Close all CSV files
 static void close_csv_files(void) {
     for (int cell_id = 2; cell_id <= 5; cell_id++) {
         if (csv_output_files[cell_id] != NULL) {
             fclose(csv_output_files[cell_id]);
             csv_output_files[cell_id] = NULL;
         }
     }
 }
 
 // Write CSV headers
 static void write_csv_headers(void) { /* headers are handled in open_csv_files() for idempotency */ }
 
 // Parse timestamp string to uint64_t
 static uint64_t parse_timestamp(const char* timestamp_str) {
     return strtoull(timestamp_str, NULL, 10);
 }
 
 // Convert NS3 timestamp to simulation time in seconds
 static double timestamp_to_sim_time(uint64_t timestamp) {
     if (base_timestamp == 0) {
         base_timestamp = timestamp;
         return 0.0;
     }
     return (double)(timestamp - base_timestamp) / 1000.0; // Convert to seconds
 }
 
 // Parse CU-CP data line
 static int parse_cu_cp_line(const char* line, cu_cp_data_t* data) {
     char* line_copy = strdup(line);
     char* token;
     int field = 0;
     
     memset(data, 0, sizeof(cu_cp_data_t));
     
     token = strtok(line_copy, ",");
     while (token != NULL && field < 30) { // Max expected fields
         switch (field) {
             case 0: // timestamp
                 data->timestamp = parse_timestamp(token);
                 break;
             case 1: // ueImsiComplete
                 strncpy(data->ue_imsi, token, sizeof(data->ue_imsi) - 1);
                 data->ue_imsi_int = atoi(token);
                 break;
             case 2: // numActiveUes
                 data->num_active_ues = atoi(token);
                 break;
             case 3: // DRB.EstabSucc.5QI.UEID (numDrb)
                 data->num_drb = atoi(token);
                 break;
             case 4: // DRB.RelActNbr.5QI.UEID (0)
                 data->num_drb_released = atoi(token);
                 break;
             case 5: // L3 serving Id(m_cellId)
                 data->serving_cell_id = atoi(token);
                 break;
             case 6: // UE (imsi)
                 // Already handled in case 1
                 break;
             case 7: // L3 serving SINR
                 data->serving_sinr = atof(token);
                 break;
             case 8: // L3 serving SINR 3gpp
                 data->serving_sinr_3gpp = atof(token);
                 break;
             // Neighbor fields (9-29)
             default:
                 if (field >= 9 && field < 30) {
                     int neighbor_idx = (field - 9) / 3;
                     if (neighbor_idx < MAX_NEIGHBORS) {
                         int sub_field = (field - 9) % 3;
                         if (sub_field == 0 && strlen(token) > 0 && strcmp(token, "-") != 0) {
                             data->neighbor_ids[neighbor_idx] = atoi(token);
                             data->num_neighbors = neighbor_idx + 1;
                         } else if (sub_field == 1 && strlen(token) > 0 && strcmp(token, "-") != 0) {
                             data->neighbor_sinrs[neighbor_idx] = atof(token);
                         } else if (sub_field == 2 && strlen(token) > 0 && strcmp(token, "-") != 0) {
                             data->neighbor_sinrs_3gpp[neighbor_idx] = atof(token);
                         }
                     }
                 }
                 break;
         }
         token = strtok(NULL, ",");
         field++;
     }
     
     free(line_copy);
     return (field > 0) ? 1 : 0;
 }
 
 // Parse CU-UP data line
 static int parse_cu_up_line(const char* line, cu_up_data_t* data) {
     char* line_copy = strdup(line);
     char* token;
     int field = 0;
     
     memset(data, 0, sizeof(cu_up_data_t));
     
     token = strtok(line_copy, ",");
     while (token != NULL && field < 12) {
         switch (field) {
             case 0: // timestamp
                 data->timestamp = parse_timestamp(token);
                 break;
             case 1: // ueImsiComplete
                 strncpy(data->ue_imsi, token, sizeof(data->ue_imsi) - 1);
                 break;
             case 2: // DRB.PdcpSduDelayDl (cellAverageLatency)
                 if (strlen(token) > 0) data->pdcp_delay_dl = atof(token);
                 break;
             case 3: // m_pDCPBytesUL (0)
                 if (strlen(token) > 0) data->pdcp_bytes_ul = atof(token);
                 break;
             case 4: // m_pDCPBytesDL (cellDlTxVolume)
                 if (strlen(token) > 0) data->pdcp_bytes_dl = atof(token);
                 break;
             case 5: // DRB.PdcpSduVolumeDl_Filter.UEID (txBytes)
                 if (strlen(token) > 0) data->pdcp_volume_dl = atof(token);
                 break;
             case 6: // Tot.PdcpSduNbrDl.UEID (txDlPackets)
                 if (strlen(token) > 0) data->pdcp_packets_dl = atoi(token);
                 break;
             case 7: // DRB.PdcpSduBitRateDl.UEID(pdcpThroughput)
                 if (strlen(token) > 0) data->pdcp_throughput = atof(token);
                 break;
             case 8: // DRB.PdcpSduDelayDl.UEID (pdcpLatency)
                 if (strlen(token) > 0) data->pdcp_latency = atof(token);
                 break;
             case 9: // QosFlow.PdcpPduVolumeDL_Filter.UEID(txPdcpPduBytesNrRlc)
                 if (strlen(token) > 0) data->qos_flow_volume_dl = atof(token);
                 break;
             case 10: // DRB.PdcpPduNbrDl.Qos.UEID (txPdcpPduNrRlc)
                 if (strlen(token) > 0) data->pdcp_pdu_packets = atoi(token);
                 break;
         }
         token = strtok(NULL, ",");
         field++;
     }
     
     free(line_copy);
     return (field > 0) ? 1 : 0;
 }
 
 // Parse DU data line
 static int parse_du_line(const char* line, du_data_t* data) {
     char* line_copy = strdup(line);
     char* token;
     int field = 0;
     
     memset(data, 0, sizeof(du_data_t));
     
     token = strtok(line_copy, ",");
     while (token != NULL && field < 60) { // Many fields in DU data
         switch (field) {
             case 0: // timestamp
                 data->timestamp = parse_timestamp(token);
                 break;
             case 1: // ueImsiComplete
                 strncpy(data->ue_imsi, token, sizeof(data->ue_imsi) - 1);
                 break;
             case 2: // plmId
                 if (strlen(token) > 0) data->plm_id = atoi(token);
                 break;
             case 3: // nrCellId
                 if (strlen(token) > 0) data->nr_cell_id = atoi(token);
                 break;
             case 4: // dlAvailablePrbs
                 if (strlen(token) > 0) data->dl_available_prbs = atoi(token);
                 break;
             case 5: // ulAvailablePrbs
                 if (strlen(token) > 0) data->ul_available_prbs = atoi(token);
                 break;
             case 6: // qci
                 if (strlen(token) > 0) data->qci = atoi(token);
                 break;
             case 7: // dlPrbUsage
                 if (strlen(token) > 0) data->dl_prb_usage = atoi(token);
                 break;
             case 8: // ulPrbUsage
                 if (strlen(token) > 0) data->ul_prb_usage = atoi(token);
                 break;
             case 9: // TB.TotNbrDl.1
                 if (strlen(token) > 0) data->tb_tot_nbr_dl = atoi(token);
                 break;
             case 10: // TB.TotNbrDlInitial
                 if (strlen(token) > 0) data->tb_tot_nbr_dl_initial = atoi(token);
                 break;
             case 11: // TB.TotNbrDlInitial.Qpsk
                 if (strlen(token) > 0) data->tb_qpsk = atoi(token);
                 break;
             case 12: // TB.TotNbrDlInitial.16Qam
                 if (strlen(token) > 0) data->tb_16qam = atoi(token);
                 break;
             case 13: // TB.TotNbrDlInitial.64Qam
                 if (strlen(token) > 0) data->tb_64qam = atoi(token);
                 break;
             case 14: // RRU.PrbUsedDl
                 if (strlen(token) > 0) data->rru_prb_used_dl = atoi(token);
                 break;
             case 15: // TB.ErrTotalNbrDl.1
                 if (strlen(token) > 0) data->tb_err_total_dl = atoi(token);
                 break;
             case 16: // QosFlow.PdcpPduVolumeDL_Filter
                 if (strlen(token) > 0) data->qos_flow_volume_dl = atof(token);
                 break;
             // MCS distribution bins (17-22)
             case 17: case 18: case 19: case 20: case 21: case 22:
                 if (strlen(token) > 0) data->mcs_dist[field - 17] = atoi(token);
                 break;
             // SINR bins (23-29)
             case 23: case 24: case 25: case 26: case 27: case 28: case 29:
                 if (strlen(token) > 0) data->sinr_bins[field - 23] = atoi(token);
                 break;
             case 30: // DRB.BufferSize.Qos
                 if (strlen(token) > 0) data->drb_buffer_size = atof(token);
                 break;
             case 31: // DRB.MeanActiveUeDl
                 if (strlen(token) > 0) data->mean_active_ue_dl = atof(token);
                 break;
             // Per-UE metrics start at field 32
             case 32: // TB.TotNbrDl.1.UEID
                 if (strlen(token) > 0) data->tb_tot_nbr_dl_ueid = atoi(token);
                 break;
             case 33: // TB.TotNbrDlInitial.UEID
                 if (strlen(token) > 0) data->tb_tot_nbr_dl_initial_ueid = atoi(token);
                 break;
             case 34: // TB.TotNbrDlInitial.Qpsk.UEID
                 if (strlen(token) > 0) data->tb_qpsk_ueid = atoi(token);
                 break;
             case 35: // TB.TotNbrDlInitial.16Qam.UEID
                 if (strlen(token) > 0) data->tb_16qam_ueid = atoi(token);
                 break;
             case 36: // TB.TotNbrDlInitial.64Qam.UEID
                 if (strlen(token) > 0) data->tb_64qam_ueid = atoi(token);
                 break;
             case 37: // TB.ErrTotalNbrDl.1.UEID
                 if (strlen(token) > 0) data->tb_err_total_dl_ueid = atoi(token);
                 break;
             case 38: // QosFlow.PdcpPduVolumeDL_Filter.UEID
                 if (strlen(token) > 0) data->qos_flow_volume_dl_ueid = atof(token);
                 break;
             case 39: // RRU.PrbUsedDl.UEID
                 if (strlen(token) > 0) data->rru_prb_used_dl_ueid = atoi(token);
                 break;
             // MCS distribution bins UEID (40-45)
             case 40: case 41: case 42: case 43: case 44: case 45:
                 if (strlen(token) > 0) data->mcs_dist_ueid[field - 40] = atoi(token);
                 break;
             // SINR bins UEID (46-52)
             case 46: case 47: case 48: case 49: case 50: case 51: case 52:
                 if (strlen(token) > 0) data->sinr_bins_ueid[field - 46] = atoi(token);
                 break;
             case 53: // DRB.BufferSize.Qos.UEID
                 if (strlen(token) > 0) data->drb_buffer_size_ueid = atof(token);
                 break;
             case 54: // DRB.UEThpDl.UEID
                 if (strlen(token) > 0) data->ue_thp_dl = atof(token);
                 break;
             case 55: // DRB.UEThpDlPdcpBased.UEID
                 if (strlen(token) > 0) data->ue_thp_dl_pdcp = atof(token);
                 break;
         }
         token = strtok(NULL, ",");
         field++;
     }
     
     free(line_copy);
     return (field > 0) ? 1 : 0;
 }
 
 // Read and fuse metrics for a specific simulation tick
 static void read_and_fuse_metrics_for_tick(int tick) {
     uint64_t target_timestamp = base_timestamp + (tick * SIMULATION_TIME_STEP_MS);
     char line[MAX_LINE_LENGTH];
     
     printf("Processing simulation tick %d (timestamp: %lu, sim_time: %.3fs)\n", 
            tick, target_timestamp, timestamp_to_sim_time(target_timestamp));
     
     // Process each cell (2-5)
     for (int cell_id = 2; cell_id <= 5; cell_id++) {
         fused_metrics_t metrics = {0};
         metrics.timestamp = target_timestamp;
         metrics.sim_time_s = timestamp_to_sim_time(target_timestamp);
         metrics.cell_id = cell_id;
         
         // Read CU-CP data
         if (cu_cp_files[cell_id] != NULL) {
             FILE* fp = fopen(cu_cp_files[cell_id], "r");
             if (fp != NULL) {
                 // Skip header
                 if (fgets(line, sizeof(line), fp) != NULL) {
                     while (fgets(line, sizeof(line), fp) != NULL) {
                         cu_cp_data_t cu_cp_data;
                         if (parse_cu_cp_line(line, &cu_cp_data)) {
                             if (cu_cp_data.timestamp == target_timestamp) {
                                 metrics.cu_cp = cu_cp_data;
                                 metrics.has_cu_cp = true;
                                 snprintf(metrics.ue_imsi, sizeof(metrics.ue_imsi), "%s", cu_cp_data.ue_imsi);
                                 break;
                             }
                         }
                     }
                 }
                 fclose(fp);
             }
         }
         
         // Read CU-UP data
         if (cu_up_files[cell_id] != NULL) {
             FILE* fp = fopen(cu_up_files[cell_id], "r");
             if (fp != NULL) {
                 // Skip header
                 if (fgets(line, sizeof(line), fp) != NULL) {
                     while (fgets(line, sizeof(line), fp) != NULL) {
                         cu_up_data_t cu_up_data;
                         if (parse_cu_up_line(line, &cu_up_data)) {
                             if (cu_up_data.timestamp == target_timestamp) {
                                 metrics.cu_up = cu_up_data;
                                 metrics.has_cu_up = true;
                                 if (strlen(metrics.ue_imsi) == 0) {
                                     snprintf(metrics.ue_imsi, sizeof(metrics.ue_imsi), "%s", cu_up_data.ue_imsi);
                                 }
                                 break;
                             }
                         }
                     }
                 }
                 fclose(fp);
             }
         }
         
         // Read DU data
         if (du_files[cell_id] != NULL) {
             FILE* fp = fopen(du_files[cell_id], "r");
             if (fp != NULL) {
                 // Skip header
                 if (fgets(line, sizeof(line), fp) != NULL) {
                     while (fgets(line, sizeof(line), fp) != NULL) {
                         du_data_t du_data;
                         if (parse_du_line(line, &du_data)) {
                             if (du_data.timestamp == target_timestamp) {
                                 metrics.du = du_data;
                                 metrics.has_du = true;
                                 if (strlen(metrics.ue_imsi) == 0) {
                                     snprintf(metrics.ue_imsi, sizeof(metrics.ue_imsi), "%s", du_data.ue_imsi);
                                 }
                                 break;
                             }
                         }
                     }
                 }
                 fclose(fp);
             }
         }
         
         // Export metrics if we have any data
         if (metrics.has_cu_cp || metrics.has_cu_up || metrics.has_du) {
             export_metrics_to_csv(&metrics);
         }
     }
 }
 
 // Export fused metrics to CSV
 static void export_metrics_to_csv(const fused_metrics_t* metrics) {
     if (csv_output_files[metrics->cell_id] == NULL) return;
     
     FILE* fp = csv_output_files[metrics->cell_id];
    
    // Base identifiers
    fprintf(fp, "%.3f,%lu,%d,%s,",
            metrics->sim_time_s, metrics->timestamp, metrics->cell_id, metrics->ue_imsi);

    // CU-CP block
    if (metrics->has_cu_cp) {
        fprintf(fp, "%d,%d,%d,%d,%.6f,%.6f,",
                metrics->cu_cp.num_active_ues,
                metrics->cu_cp.num_drb,
                metrics->cu_cp.num_drb_released,
                metrics->cu_cp.serving_cell_id,
                metrics->cu_cp.serving_sinr,
                metrics->cu_cp.serving_sinr_3gpp);
        // 8 neighbors x (id,sinr,sinr3gpp)
        for (int n = 0; n < 8; n++) {
            int id = (n < metrics->cu_cp.num_neighbors) ? metrics->cu_cp.neighbor_ids[n] : 0;
            double s = (n < metrics->cu_cp.num_neighbors) ? metrics->cu_cp.neighbor_sinrs[n] : 0.0;
            double s3 = (n < metrics->cu_cp.num_neighbors) ? metrics->cu_cp.neighbor_sinrs_3gpp[n] : 0.0;
            fprintf(fp, "%d,%.6f,%.6f,", id, s, s3);
        }
    } else {
        // numActiveUes,numDrb,numDrbReleased,servingCellId,servingSinr,servingSinr3gpp
        fprintf(fp, ",,,,,");
        // 8 neighbor triplets
        for (int n = 0; n < 8; n++) fprintf(fp, ",,,");
    }

    // CU-UP block
    if (metrics->has_cu_up) {
        fprintf(fp, "%.6f,%.6f,%.6f,%.6f,%d,%.6f,%.6f,%.6f,%d,",
                metrics->cu_up.pdcp_delay_dl,
                metrics->cu_up.pdcp_bytes_ul,
                metrics->cu_up.pdcp_bytes_dl,
                metrics->cu_up.pdcp_volume_dl,
                metrics->cu_up.pdcp_packets_dl,
                metrics->cu_up.pdcp_throughput,
                metrics->cu_up.pdcp_latency,
                metrics->cu_up.qos_flow_volume_dl,
                metrics->cu_up.pdcp_pdu_packets);
    } else {
        // 9 cu-up fields
        for (int i = 0; i < 9; i++) fprintf(fp, ",");
    }

    // DU block
    if (metrics->has_du) {
        fprintf(fp, "%d,%d,%d,%d,%d,%d,%d,",
                metrics->du.plm_id,
                metrics->du.nr_cell_id,
                metrics->du.dl_available_prbs,
                metrics->du.ul_available_prbs,
                metrics->du.qci,
                metrics->du.dl_prb_usage,
                metrics->du.ul_prb_usage);

        fprintf(fp, "%d,%d,%d,%d,%d,%d,%d,%.6f,",
                metrics->du.tb_tot_nbr_dl,
                metrics->du.tb_tot_nbr_dl_initial,
                metrics->du.tb_qpsk,
                metrics->du.tb_16qam,
                metrics->du.tb_64qam,
                metrics->du.rru_prb_used_dl,
                metrics->du.tb_err_total_dl,
                metrics->du.qos_flow_volume_dl);

        for (int i = 0; i < 6; i++) fprintf(fp, "%d,", metrics->du.mcs_dist[i]);
        for (int i = 0; i < 7; i++) fprintf(fp, "%d,", metrics->du.sinr_bins[i]);

        fprintf(fp, "%.6f,%.6f,",
                metrics->du.drb_buffer_size,
                metrics->du.mean_active_ue_dl);

        fprintf(fp, "%d,%d,%d,%d,%d,%d,",
                metrics->du.tb_tot_nbr_dl_ueid,
                metrics->du.tb_tot_nbr_dl_initial_ueid,
                metrics->du.tb_qpsk_ueid,
                metrics->du.tb_16qam_ueid,
                metrics->du.tb_64qam_ueid,
                metrics->du.tb_err_total_dl_ueid);

        fprintf(fp, "%.6f,%d,", metrics->du.qos_flow_volume_dl_ueid, metrics->du.rru_prb_used_dl_ueid);
        for (int i = 0; i < 6; i++) fprintf(fp, "%d,", metrics->du.mcs_dist_ueid[i]);
        for (int i = 0; i < 7; i++) fprintf(fp, "%d,", metrics->du.sinr_bins_ueid[i]);
        fprintf(fp, "%.6f,%.6f,",
                metrics->du.drb_buffer_size_ueid,
                metrics->du.ue_thp_dl);
        fprintf(fp, "%.6f", metrics->du.ue_thp_dl_pdcp);
    } else {
        // DU has 7 + 8 + 6 + 7 + 2 + 6 + 2 + 6 + 7 + 3 = 54 fields after the cu-up block
        // We will emit the exact number of commas to align with header
        int du_fields = 54;
        for (int i = 0; i < du_fields; i++) {
            fprintf(fp, ",");
        }
    }

     fprintf(fp, "\n");
     fflush(fp);
     // Ensure durability on crash/CTRL+C: flush OS buffers
     int fd = fileno(fp);
     if (fd >= 0) {
         fsync(fd);
     }
 }
 
 // Metrics collection thread (simulates 100ms KPM callback)
 // (No polling thread) — RIC callback drives timing now
 
 // Signal handler for graceful shutdown
 static void signal_handler(int sig) {
     printf("\nReceived signal %d, shutting down gracefully...\n", sig);
     cleanup_and_exit();
     exit(0);
 }
 
// Cleanup and exit
static void cleanup_and_exit(void) {
    printf("Cleaning up and closing files...\n");
    close_csv_files();
    close_network_params_files();
    printf("Cleanup complete.\n");
}

// ==================== Network Parameters Functions ====================

// Initialize network parameters output files (one per cell)
static void init_network_params_files(void) {
    for (int cell_id = 2; cell_id <= 5; cell_id++) {
        snprintf(network_params_filenames[cell_id], sizeof(network_params_filenames[cell_id]),
                "%s/cell_%d_network_metrics.csv", CSV_OUTPUT_DIR, cell_id);
        
        network_params_files[cell_id] = fopen(network_params_filenames[cell_id], "w");
        if (network_params_files[cell_id] == NULL) {
            printf("Warning: Could not create network parameters file: %s\n", network_params_filenames[cell_id]);
            continue;
        }
        
        // Write CSV header
        fprintf(network_params_files[cell_id], "timestamp,sim_time_s,cell_id,total_active_ues,avg_latency_ms,max_latency_ms,min_latency_ms,");
        fprintf(network_params_files[cell_id], "avg_throughput_mbps,total_throughput_mbps,avg_sinr_db,min_sinr_db,max_sinr_db,");
        fprintf(network_params_files[cell_id], "total_prb_usage_dl,total_prb_available_dl,prb_utilization_percent,packet_loss_rate_percent,");
        fprintf(network_params_files[cell_id], "handover_count,energy_consumption_j,cells_energy_saving,");
        fprintf(network_params_files[cell_id], "avg_buffer_size_kb,max_buffer_size_kb\n");
        
        fflush(network_params_files[cell_id]);
        printf("Initialized network parameters CSV file: %s\n", network_params_filenames[cell_id]);
    }
}

// Close network parameters files
static void close_network_params_files(void) {
    for (int cell_id = 2; cell_id <= 5; cell_id++) {
        if (network_params_files[cell_id] != NULL) {
            fclose(network_params_files[cell_id]);
            network_params_files[cell_id] = NULL;
        }
    }
}

// Read energy data from NS3 gnbs.txt file for a specific cell
static int read_gnbs_energy_data(int cell_id, uint64_t target_timestamp, double* total_energy, double* max_energy, int* active_cells, int* es_cells) {
    FILE* fp = fopen(NS3_GNBS_FILE, "r");
    if (fp == NULL) {
        static int warn_once = 0;
        if (!warn_once) {
            printf("Warning: Cannot open NS3 gnbs file: %s\n", NS3_GNBS_FILE);
            warn_once = 1;
        }
        return 0;
    }
    
    char line[MAX_LINE_LENGTH];
    *total_energy = 0.0;
    *max_energy = 0.0;
    *active_cells = 0;
    *es_cells = 0;
    
    // Skip header
    if (fgets(line, sizeof(line), fp) == NULL) {
        fclose(fp);
        return 0;
    }
    
    // Read lines and find matching timestamp and cell_id
    while (fgets(line, sizeof(line), fp) != NULL) {
        uint64_t ts;
        int gNB_id;
        double x, y;
        uint64_t sim_id;
        int es_state;
        double curr_ec, max_ec, total_curr_ec;
        
        // Parse: timestamp,id,x,y,simid,ESstate,currEC,maxEC,totalcurrEC
        int parsed = sscanf(line, "%lu,%d,%lf,%lf,%lu,%d,%lf,%lf,%lf",
                           &ts, &gNB_id, &x, &y, &sim_id, &es_state, &curr_ec, &max_ec, &total_curr_ec);
        
        if (parsed >= 9 && ts == target_timestamp && gNB_id == cell_id) {
            *total_energy = curr_ec;
            *max_energy = max_ec;
            *active_cells = 1;
            if (es_state == 1) {
                *es_cells = 1;
            }
            fclose(fp);
            return 1;
        }
    }
    
    fclose(fp);
    return 0;
}

// Read UE count from NS3 ue_position.txt file for a specific cell
static int read_ue_count_for_cell(int cell_id, uint64_t target_timestamp) {
    FILE* fp = fopen(NS3_UE_POSITION_FILE, "r");
    if (fp == NULL) {
        static int warn_once = 0;
        if (!warn_once) {
            printf("Warning: Cannot open NS3 UE position file: %s\n", NS3_UE_POSITION_FILE);
            warn_once = 1;
        }
        return 0;
    }
    
    char line[MAX_LINE_LENGTH];
    int ue_count = 0;
    int ue_ids[MAX_UES] = {0};
    
    // Skip header
    if (fgets(line, sizeof(line), fp) == NULL) {
        fclose(fp);
        return 0;
    }
    
    // Read lines and find matching timestamp and cell
    while (fgets(line, sizeof(line), fp) != NULL) {
        uint64_t ts;
        int ue_id;
        double x, y;
        char type[16];
        int cell;
        uint64_t sim_id;
        
        // Parse: timestamp,id,x,y,type,cell,simid
        int parsed = sscanf(line, "%lu,%d,%lf,%lf,%[^,],%d,%lu",
                           &ts, &ue_id, &x, &y, type, &cell, &sim_id);
        
        if (parsed >= 7 && ts == target_timestamp && cell == cell_id) {
            // Count unique UE IDs for this cell
            int found = 0;
            for (int i = 0; i < ue_count; i++) {
                if (ue_ids[i] == ue_id) {
                    found = 1;
                    break;
                }
            }
            if (!found && ue_count < MAX_UES) {
                ue_ids[ue_count++] = ue_id;
            }
        }
    }
    
    fclose(fp);
    return ue_count;
}

// Aggregate network parameters for a specific cell at a specific tick
static void aggregate_network_parameters(int cell_id, int tick_idx, network_params_t* params) {
    memset(params, 0, sizeof(network_params_t));
    
    uint64_t target_ts = base_timestamp + (uint64_t)tick_idx * SIMULATION_TIME_STEP_MS;
    params->timestamp = target_ts;
    params->sim_time_s = timestamp_to_sim_time(target_ts);
    
    // Initialize min/max values
    params->min_latency_ms = 999999.0;
    params->max_latency_ms = 0.0;
    params->min_sinr_db = 999999.0;
    params->max_sinr_db = -999999.0;
    
    // Aggregate metrics from CACHED data for this specific cell
    int total_ues = 0;
    double sum_latency = 0.0;
    double sum_throughput = 0.0;
    double sum_sinr = 0.0;
    int sinr_count = 0;
    int latency_count = 0;
    int total_tb_dl = 0;
    int total_tb_err = 0;
    double sum_buffer_size = 0.0;
    int buffer_count = 0;
    
    // Use cached data for this cell
    int cp_n = tick_cache[cell_id].cp_count;
    int up_n = tick_cache[cell_id].up_count;
    int du_n = tick_cache[cell_id].du_count;
    
    cu_cp_data_t* cp_rows = tick_cache[cell_id].cp_rows;
    cu_up_data_t* up_rows = tick_cache[cell_id].up_rows;
    du_data_t* du_rows = tick_cache[cell_id].du_rows;
    
    // Aggregate from CU-CP
    for (int i = 0; i < cp_n; i++) {
        if (cp_rows[i].serving_sinr > -100.0) {
            sum_sinr += cp_rows[i].serving_sinr;
            sinr_count++;
            if (cp_rows[i].serving_sinr < params->min_sinr_db) params->min_sinr_db = cp_rows[i].serving_sinr;
            if (cp_rows[i].serving_sinr > params->max_sinr_db) params->max_sinr_db = cp_rows[i].serving_sinr;
        }
        total_ues++;
    }
    
    // Aggregate from CU-UP
    for (int i = 0; i < up_n; i++) {
        if (up_rows[i].pdcp_latency > 0.0) {
            sum_latency += up_rows[i].pdcp_latency;
            latency_count++;
            if (up_rows[i].pdcp_latency < params->min_latency_ms) params->min_latency_ms = up_rows[i].pdcp_latency;
            if (up_rows[i].pdcp_latency > params->max_latency_ms) params->max_latency_ms = up_rows[i].pdcp_latency;
        }
        if (up_rows[i].pdcp_throughput > 0.0) {
            sum_throughput += up_rows[i].pdcp_throughput;
        }
    }
    
    // Aggregate from DU
    for (int i = 0; i < du_n; i++) {
        params->total_prb_usage_dl += du_rows[i].dl_prb_usage;
        params->total_prb_available_dl += du_rows[i].dl_available_prbs;
        total_tb_dl += du_rows[i].tb_tot_nbr_dl_ueid;
        total_tb_err += du_rows[i].tb_err_total_dl_ueid;
        
        if (du_rows[i].drb_buffer_size_ueid > 0.0) {
            sum_buffer_size += du_rows[i].drb_buffer_size_ueid;
            buffer_count++;
            if (du_rows[i].drb_buffer_size_ueid > params->max_buffer_size_kb) {
                params->max_buffer_size_kb = du_rows[i].drb_buffer_size_ueid;
            }
        }
    }
    
    // Calculate averages
    params->total_active_ues = total_ues;
    params->avg_latency_ms = (latency_count > 0) ? (sum_latency / latency_count) : 0.0;
    params->avg_throughput_mbps = sum_throughput / 1000000.0; // bps to Mbps
    params->total_throughput_mbps = sum_throughput / 1000000.0;
    params->avg_sinr_db = (sinr_count > 0) ? (sum_sinr / sinr_count) : 0.0;
    
    // PRB utilization
    if (params->total_prb_available_dl > 0) {
        params->prb_utilization_percent = (100.0 * params->total_prb_usage_dl) / params->total_prb_available_dl;
    }
    
    // Packet loss rate
    if (total_tb_dl > 0) {
        params->packet_loss_rate_percent = (100.0 * total_tb_err) / total_tb_dl;
    }
    
    // Average buffer size
    if (buffer_count > 0) {
        params->avg_buffer_size_kb = sum_buffer_size / buffer_count;
    }
    
    // Read energy data from NS3 gnbs.txt for this cell
    double energy_j = 0.0;
    double max_energy_j = 0.0;
    int active = 0;
    int es_state = 0;
    read_gnbs_energy_data(cell_id, target_ts, &energy_j, &max_energy_j, &active, &es_state);
    params->energy_consumption_total_j = energy_j;
    params->energy_consumption_max_j = max_energy_j;
    params->cells_active = active;
    params->cells_energy_saving = es_state;
    
    // Read UE count from NS3 ue_position.txt for this cell
    int ns3_ue_count = read_ue_count_for_cell(cell_id, target_ts);
    if (ns3_ue_count > 0) {
        params->total_active_ues = ns3_ue_count;
    }
    
    // Fix min values if no data
    if (params->min_latency_ms > 999998.0) params->min_latency_ms = 0.0;
    if (params->min_sinr_db > 999998.0) params->min_sinr_db = 0.0;
}

// Write network parameters to file (append CSV row) for a specific cell
static void write_network_parameters(int cell_id, const network_params_t* params) {
    if (network_params_files[cell_id] == NULL) {
        return;
    }
    
    FILE* fp = network_params_files[cell_id];
    
    // Append CSV row with all parameters
    fprintf(fp, "%lu,%.3f,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%d,%d,%.2f,%.4f,%d,%.2f,%d,%.2f,%.2f\n",
            params->timestamp,
            params->sim_time_s,
            cell_id,
            params->total_active_ues,
            params->avg_latency_ms,
            params->max_latency_ms,
            params->min_latency_ms,
            params->avg_throughput_mbps,
            params->total_throughput_mbps,
            params->avg_sinr_db,
            params->min_sinr_db,
            params->max_sinr_db,
            params->total_prb_usage_dl,
            params->total_prb_available_dl,
            params->prb_utilization_percent,
            params->packet_loss_rate_percent,
            params->handover_count,
            params->energy_consumption_total_j,
            params->cells_energy_saving,
            params->avg_buffer_size_kb,
            params->max_buffer_size_kb);
    
    fflush(fp);
}

// Main function
 int main(int argc, char* argv[]) {
     (void)argc;
     (void)argv;
     
     printf("ODINE xApp v5 - NS3 File-based Metrics Collection\n");
     printf("================================================\n");
     
     // Initialize mutex
     if (pthread_mutex_init(&mtx, NULL) != 0) {
         printf("Error: Failed to initialize mutex\n");
         return 1;
     }
     
     // Set up signal handlers
     signal(SIGINT, signal_handler);
     signal(SIGTERM, signal_handler);
     
    // Create output directory and files
   create_csv_output_directory();
   clean_csv_files();
   open_csv_files();
    write_csv_headers();
    
    // Initialize network parameters files (one per cell)
    init_network_params_files();
     
     // Initialize base timestamp from first file
     for (int cell_id = 2; cell_id <= 5; cell_id++) {
         if (cu_cp_files[cell_id] != NULL) {
             FILE* fp = fopen(cu_cp_files[cell_id], "r");
             if (fp != NULL) {
                 char line[MAX_LINE_LENGTH];
                 if (fgets(line, sizeof(line), fp) != NULL && // Skip header
                     fgets(line, sizeof(line), fp) != NULL) {
                     cu_cp_data_t data;
                     if (parse_cu_cp_line(line, &data)) {
                         base_timestamp = data.timestamp;
                         printf("Base timestamp set to: %lu\n", base_timestamp);
                         break;
                     }
                 }
                 fclose(fp);
             }
         }
     }
     
     if (base_timestamp == 0) {
         printf("Error: Could not determine base timestamp\n");
         cleanup_and_exit();
         return 1;
     }
     
    // Establish dummy KPM subscription and RC probe without interfering with file-based collection
    setup_dummy_kpm_and_rc();

    printf("Starting metrics collection...\n");
     printf("CSV files will be written to: %s\n", CSV_OUTPUT_DIR);
     printf("Press Ctrl+C to stop\n\n");
 
     // Initialize per-cell readers
     for (int cell = 2; cell <= 5; cell++) {
         init_reader_for_cell(cell);
     }
 
    // Polling loop: advance simulation tick only when rows for that tick appear, otherwise retry every 10ms
    int tick_idx = 0;
    while (1) {
        int appended_any = 0;
        for (int cell = 2; cell <= 5; cell++) {
            appended_any += read_all_records_for_cell_tick(cell, tick_idx);
        }
        if (appended_any > 0) {
            // Aggregate and write network parameters per cell for this tick
            for (int cell = 2; cell <= 5; cell++) {
                network_params_t net_params;
                aggregate_network_parameters(cell, tick_idx, &net_params);
                write_network_parameters(cell, &net_params);
            }
            
            // Log network parameters every tick (shows CSV updates in real-time)
            if (tick_idx % 10 == 0) { // Summary log every 1 second (10 ticks * 100ms)
                // Show aggregated summary across all cells for monitoring
                int total_ues = 0;
                double total_throughput = 0.0;
                double avg_sinr = 0.0;
                int sinr_count = 0;
                for (int cell = 2; cell <= 5; cell++) {
                    network_params_t np;
                    aggregate_network_parameters(cell, tick_idx, &np);
                    total_ues += np.total_active_ues;
                    total_throughput += np.total_throughput_mbps;
                    if (np.avg_sinr_db != 0.0) {
                        avg_sinr += np.avg_sinr_db;
                        sinr_count++;
                    }
                }
                avg_sinr = (sinr_count > 0) ? (avg_sinr / sinr_count) : 0.0;
                printf("[Tick %d, SimTime=%.1fs] Total UEs=%d, Total Throughput=%.2fMbps, Avg SINR=%.2fdB across all cells\n",
                       tick_idx, timestamp_to_sim_time(base_timestamp + (uint64_t)tick_idx * SIMULATION_TIME_STEP_MS), 
                       total_ues, total_throughput, avg_sinr);
            } else if (tick_idx == 1) {
                // First tick - show we're collecting data
                printf("[Tick %d] First network parameters rows written to per-cell CSV files\n", tick_idx);
            }
            
            tick_idx++;
            continue;
        }
        usleep(10000); // 10 ms real-time polling
    }
     
     cleanup_and_exit();
     return 0;
 }
 