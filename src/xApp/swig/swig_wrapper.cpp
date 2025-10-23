//#include "FlexRIC.h"
#include "swig_wrapper.h"

#ifdef XAPP_LANG_PYTHON
#include "Python.h"
#endif

#include "../e42_xapp_api.h"

#include "../../sm/mac_sm/mac_sm_id.h"
#include "../../sm/rlc_sm/rlc_sm_id.h"
#include "../../sm/pdcp_sm/pdcp_sm_id.h"
#include "../../sm/gtp_sm/gtp_sm_id.h"
#include "../../sm/slice_sm/slice_sm_id.h"
#include "../../util/conf_file.h"

#include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie.h"
#include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/data/meas_type.h"       // NAME_MEAS_TYPE için
#include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/data/enum_value.h"      // TRUE_ENUM_VALUE için
#include "../../util/byte_array.h" 
#include "../../util/e.h"

#include <arpa/inet.h>
#include <cassert>
#include <ctime>
#include <cstdlib>
#include <pthread.h>
#include <unistd.h>
#include <iostream>

static
bool initialized = false;


static
const char* convert_period(Interval  inter_arg)
{
  if(inter_arg == Interval::ms_1 ){
    return "1_ms";
  } else if (inter_arg == Interval::ms_2) {
    return "2_ms";
  } else if(inter_arg == Interval::ms_5) {
    return "5_ms";
  } else if(inter_arg == Interval::ms_10) {
    return "10_ms";
  } else {
    assert(0 != 0 && "Unknown type");
    return "1_ms"; // Default fallback
  }
}

void init()
{
  assert(initialized == false && "Already initialized!");

  int const argc = 1;
  char** argv = NULL;
  fr_args_t args = init_fr_args(argc, argv);

  initialized = true; 

  init_xapp_api(&args);
}

void xapp_wait(void)
{
  return xapp_wait_end_api();
}

bool try_stop()
{
  return try_stop_xapp_api();
}

std::vector<E2Node> conn_e2_nodes(void)
{
  e2_node_arr_xapp_t arr = e2_nodes_xapp_api();

  std::vector<E2Node> x; //(arr.len);

  for(int i = 0; i < arr.len; ++i){

    E2Node tmp;

    e2_node_connected_xapp_t const* src = &arr.n[i];
    tmp.id = cp_global_e2_node_id(&src->id); 

    std::vector<ran_function_t> ran_func;//(src->len_rf);

    for(size_t j = 0; j < src->len_rf; ++j){
      //ran_function_t rf = {.id = src->rf[i].id, .rev = src->rf[i].rev }; //cp_ran_function(&src->ack_rf[j]);
      // DOĞRU SATIR ▼▼▼
      //ran_function_t rf = {.id = src->rf[j].id, .rev = src->rf[j].rev };
      //ran_function_t rf = cp_ran_function( (ran_function_t*)&src->rf[j] );
      //ran_func.push_back(rf);// [j] = rf;
      // 1. Hedef nesneyi oluşturalım.
      ran_function_t rf;

      // 2. ID ve Revizyon gibi basit alanları doğrudan kopyalayalım.
      rf.id = src->rf[j].id;
      rf.rev = src->rf[j].rev;

      // 3. Tanım (defn) alanını "elle" ve güvenli bir şekilde kopyalayalım.
      byte_array_t* src_oid = src->rf[j].oid;
      if (src_oid != NULL && src_oid->len > 0 && src_oid->buf != NULL) {
          // Hedef buffer için yeni, temiz bir hafıza alanı ayıralım.
          // Not: 'unsigned char' C/C++'da bir byte'ı temsil eden standart yoldur.
          rf.defn.buf = (unsigned char*)calloc(src_oid->len, sizeof(unsigned char));
          // Kaynaktaki veriyi bu yeni alana bayt bayt kopyalayalım.
          memcpy(rf.defn.buf, src_oid->buf, src_oid->len);
          // Hedefin uzunluğunu ayarlayalım.
          rf.defn.len = src_oid->len;
      } else {
          // Eğer kaynakta tanım yoksa, hedefi de boş olarak ayarlayalım.
          rf.defn = {0}; 
      }
      
      // 4. İçi tamamen doldurulmuş 'rf' nesnesini listeye ekleyelim.
      ran_func.push_back(rf);
      
      
      
    }
    tmp.ran_func = ran_func;
    x.push_back(tmp);//[i] = tmp;
  }

  free_e2_node_arr_xapp(&arr);

  return x;
}

static 
mac_cb* hndlr_mac_cb; 

static
void sm_cb_mac(sm_ag_if_rd_t const* rd)
{
  assert(rd != NULL);
  assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
  assert(rd->ind.type == MAC_STATS_V0);
  assert(hndlr_mac_cb != NULL);

  mac_ind_data_t const* data = &rd->ind.mac; 

  swig_mac_ind_msg_t ind;
  ind.tstamp = data->msg.tstamp;

  for(uint32_t i = 0; i < data->msg.len_ue_stats; ++i){
      mac_ue_stats_impl_t tmp = cp_mac_ue_stats_impl(&data->msg.ue_stats[i]) ;
      ind.ue_stats.emplace_back(tmp);
  }

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

    hndlr_mac_cb->handle(&ind);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}

int report_mac_sm(global_e2_node_id_t* id, Interval inter_arg, mac_cb* handler)
{
  assert(id != NULL);
  assert(handler != NULL);

  hndlr_mac_cb = handler;

  const char* period = convert_period(inter_arg);
  
  sm_ans_xapp_t ans = report_sm_xapp_api(id, SM_MAC_ID, (void*)period, sm_cb_mac);
  assert(ans.success == true); 
  return ans.u.handle;
}


void rm_report_mac_sm(int handle)
{

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

//  assert(hndlr_mac_ans.u.handle != 0);
  rm_report_sm_xapp_api(handle);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}


//////////////////////////////////////
// RLC SM   
/////////////////////////////////////

//static
//pthread_t t_rlc;

static 
rlc_cb* hndlr_rlc_cb; 

static
void sm_cb_rlc(sm_ag_if_rd_t const* rd)
{
  assert(rd != NULL);
  assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
  assert(rd->ind.type == RLC_STATS_V0);
  assert(hndlr_rlc_cb != NULL);

  rlc_ind_data_t const* data = &rd->ind.rlc; 

  swig_rlc_ind_msg_t ind;
  ind.tstamp = data->msg.tstamp;

  for(uint32_t i = 0; i < data->msg.len; ++i){
    rlc_radio_bearer_stats_t tmp = data->msg.rb[i];
    ind.rb_stats.push_back(tmp);
  }

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

    hndlr_rlc_cb->handle(&ind);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}

int report_rlc_sm(global_e2_node_id_t* id, Interval inter_arg, rlc_cb* handler)
{

  assert(id != NULL);
  assert(handler != NULL);

  hndlr_rlc_cb = handler;

  const char* period = convert_period(inter_arg);

  sm_ans_xapp_t ans = report_sm_xapp_api(id, SM_RLC_ID, (void*)period, sm_cb_rlc);
  assert(ans.success == true); 
  return ans.u.handle;
}

void rm_report_rlc_sm(int handler)
{

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

  rm_report_sm_xapp_api(handler);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}



//////////////////////////////////////
// PDCP 
/////////////////////////////////////

static 
pdcp_cb* hndlr_pdcp_cb; 

static
void sm_cb_pdcp(sm_ag_if_rd_t const* rd)
{
  assert(rd != NULL);
  assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
  assert(rd->ind.type == PDCP_STATS_V0);
  assert(hndlr_pdcp_cb != NULL);

  pdcp_ind_data_t const* data = &rd->ind.pdcp; 

  swig_pdcp_ind_msg_t ind;
  ind.tstamp = data->msg.tstamp;

  for(uint32_t i = 0; i < data->msg.len; ++i){
    pdcp_radio_bearer_stats_t tmp = data->msg.rb[i];
    ind.rb_stats.push_back(tmp);
  }

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

    hndlr_pdcp_cb->handle(&ind);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}

int report_pdcp_sm(global_e2_node_id_t* id, Interval inter_arg, pdcp_cb* handler)
{
  assert(id != NULL);
  assert(handler != NULL);

  hndlr_pdcp_cb = handler;

  const char* period = convert_period(inter_arg);
  sm_ans_xapp_t ans = report_sm_xapp_api(id , SM_PDCP_ID, (void*)period, sm_cb_pdcp);
  assert(ans.success == true); 
  return ans.u.handle;
}

void rm_report_pdcp_sm(int handler)
{

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

  rm_report_sm_xapp_api(handler);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}

//////////////////////////////////////
// SLICE Indication & Control
/////////////////////////////////////

static
slice_cb* hndlr_slice_cb;

static
void sm_cb_slice(sm_ag_if_rd_t const* rd)
{
  assert(rd != NULL);
  assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
  assert(rd->ind.type == SLICE_STATS_V0);
  assert(hndlr_slice_cb != NULL);

  slice_ind_data_t const* data = &rd->ind.slice;

  swig_slice_ind_msg_t ind;
  ind.tstamp = data->msg.tstamp;


  ind.slice_stats.dl.len_slices = data->msg.slice_conf.dl.len_slices;
  ind.slice_stats.dl.sched_name.push_back(data->msg.slice_conf.dl.sched_name);
  for (size_t i = 0; i < ind.slice_stats.dl.len_slices; ++i) {
    swig_fr_slice_t tmp;
    tmp.id = data->msg.slice_conf.dl.slices[i].id;
    tmp.label.push_back(data->msg.slice_conf.dl.slices[i].label);
    tmp.sched.push_back(data->msg.slice_conf.dl.slices[i].sched);
    tmp.params = data->msg.slice_conf.dl.slices[i].params;
    ind.slice_stats.dl.slices.emplace_back(tmp);
  }

  ind.ue_slice_stats.len_ue_slice = data->msg.ue_slice_conf.len_ue_slice;
  for (size_t i = 0; i < ind.ue_slice_stats.len_ue_slice; ++i) {
    ue_slice_assoc_t tmp_ue;
    tmp_ue.rnti = data->msg.ue_slice_conf.ues[i].rnti;
    tmp_ue.dl_id = data->msg.ue_slice_conf.ues[i].dl_id;
    tmp_ue.ul_id = data->msg.ue_slice_conf.ues[i].ul_id;
    ind.ue_slice_stats.ues.emplace_back(tmp_ue);
  }

#ifdef XAPP_LANG_PYTHON
  PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

  hndlr_slice_cb->handle(&ind);

#ifdef XAPP_LANG_PYTHON
  PyGILState_Release(gstate);
#endif

}

int report_slice_sm(global_e2_node_id_t* id, Interval inter_arg, slice_cb* handler)
{
  assert( id != NULL);
  (void)inter_arg;
  assert(handler != NULL);

  hndlr_slice_cb = handler;

  const char* period = convert_period(inter_arg);
  sm_ans_xapp_t ans = report_sm_xapp_api(id, SM_SLICE_ID, (void*)period, sm_cb_slice);
  assert(ans.success == true);
  return ans.u.handle;
}

void rm_report_slice_sm(int handler)
{

#ifdef XAPP_LANG_PYTHON
  PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

  rm_report_sm_xapp_api(handler);

#ifdef XAPP_LANG_PYTHON
  PyGILState_Release(gstate);
#endif

}

void control_slice_sm(global_e2_node_id_t* id, slice_ctrl_msg_t* ctrl)
{
  assert(id != NULL);
  assert(ctrl != NULL);

  if(ctrl->type == SLICE_CTRL_SM_V0_ADD){
    slice_conf_t* s_conf = &ctrl->u.add_mod_slice;
    assert(s_conf->dl.sched_name != NULL);

    if (s_conf->dl.len_slices == 0)
      std::cout << "RESET DL SLICE, algo = NONE" << '\n';
    for(size_t i =0; i < s_conf->dl.len_slices; ++i) {
      fr_slice_t *s = &s_conf->dl.slices[i];
      assert(s->len_sched != 0);
      assert(s->sched != NULL);
      slice_params_t *p = &s->params;
      if (p->type == SLICE_ALG_SM_V0_STATIC) {
        static_slice_t *sta_sli = &p->u.sta;
        std::cout << "ADD STATIC DL SLICE: id " << s->id <<
                  ", label " << s->label <<
                  ", pos_low " << sta_sli->pos_low <<
                  ", pos_high " << sta_sli->pos_high << '\n';
      } else if (p->type == SLICE_ALG_SM_V0_NVS) {
        nvs_slice_t *nvs_sli = &p->u.nvs;
        if (nvs_sli->conf == SLICE_SM_NVS_V0_RATE)
          std::cout << "ADD NVS DL SLICE: id " << s->id <<
                    ", label " << s->label <<
                    ", conf " << nvs_sli->conf << "(rate)" <<
                    ", mbps_required " << nvs_sli->u.rate.u1.mbps_required <<
                    ", mbps_reference " << nvs_sli->u.rate.u2.mbps_reference << '\n';
        else if (nvs_sli->conf == SLICE_SM_NVS_V0_CAPACITY)
          std::cout << "ADD NVS DL SLICE: id " << s->id <<
                    ", label " << s->label <<
                    ", conf " << nvs_sli->conf << "(capacity)" <<
                    ", pct_reserved " << nvs_sli->u.capacity.u.pct_reserved << '\n';
        else assert(0 != 0 && "Unknow NVS conf");
      } else if (p->type == SLICE_ALG_SM_V0_EDF) {
        edf_slice_t *edf_sli = &p->u.edf;
        std::cout << "ADD EDF DL SLICE: id " << s->id <<
                  ", label " << s->label <<
                  ", deadline " << edf_sli->deadline <<
                  ", guaranteed_prbs " << edf_sli->guaranteed_prbs <<
                  ", max_replenish " << edf_sli->max_replenish << '\n';
      } else assert(0 != 0 && "Unknow slice algo type");
    }
  } else if(ctrl->type == SLICE_CTRL_SM_V0_UE_SLICE_ASSOC){
    for (size_t i = 0; i <  ctrl->u.ue_slice.len_ue_slice; ++i)
      std::cout << "ASSOC DL SLICE: rnti " << std::hex << ctrl->u.ue_slice.ues[i].rnti <<
                ", to slice id " << ctrl->u.ue_slice.ues[i].dl_id << '\n';
  } else if (ctrl->type == SLICE_CTRL_SM_V0_DEL) {
    del_slice_conf_t* d_conf = &ctrl->u.del_slice;
    for (size_t i = 0; i <  d_conf->len_dl; ++i)
      std::cout << "DEL DL SLICE: id " << d_conf->dl[i] << '\n';
    // TODO: UL

  } else {
    assert(0!=0 && "not foreseen case");
  }

  //sm_ag_if_wr_t wr;
  //wr.type = CONTROL_SM_AG_IF_WR;
  //wr.ctrl.type = SLICE_CTRL_REQ_V0;
  //wr.ctrl.slice_req_ctrl.msg = 
  slice_ctrl_req_data_t cp = {.msg = cp_slice_ctrl_msg(ctrl)};  
  control_sm_xapp_api(id, SM_SLICE_ID, &cp);
}

//////////////////////////////////////
// GTP SM   
/////////////////////////////////////

static 
gtp_cb* hndlr_gtp_cb; 

static
void sm_cb_gtp(sm_ag_if_rd_t const* rd)
{
  assert(rd != NULL);
  assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
  assert(rd->ind.type == GTP_STATS_V0);
  assert(hndlr_gtp_cb != NULL);

  gtp_ind_data_t const* data = &rd->ind.gtp; 

  swig_gtp_ind_msg_t ind;
  ind.tstamp = data->msg.tstamp;

  for(uint32_t i = 0; i < data->msg.len; ++i){
    gtp_ngu_t_stats_t tmp = data->msg.ngut[i];
    ind.gtp_stats.push_back(tmp);
  }

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

    hndlr_gtp_cb->handle(&ind);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}

int report_gtp_sm(global_e2_node_id_t* id, Interval inter_arg, gtp_cb* handler)
{
  assert(id != NULL);
  assert(handler != NULL);

  hndlr_gtp_cb = handler;

  const char* period = convert_period(inter_arg);
  sm_ans_xapp_t ans = report_sm_xapp_api(id, SM_GTP_ID, (void*)period, sm_cb_gtp);
  assert(ans.success == true); 
  return ans.u.handle;
}

void rm_report_gtp_sm(int handler)
{

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

  rm_report_sm_xapp_api(handler);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif

}

// Gerekli KPM ID'sini (SM_KPM_ID) tanımlayan header dosyasını ekliyoruz.
#include "../../sm/kpm_sm/kpm_sm_v03.00/kpm_sm_id.h"

//////////////////////////////////////
// KPM SM
/////////////////////////////////////

static 
kpm_cb* hndlr_kpm_cb = NULL;

// C-seviyesi callback fonksiyonu (VERİ DÖNÜŞÜMÜNÜN YAPILDIĞI YER)
static
void sm_cb_kpm(sm_ag_if_rd_t const* rd)
{
    assert(rd != NULL);
    assert(rd->type == INDICATION_MSG_AGENT_IF_ANS_V0);
    assert(hndlr_kpm_cb != NULL);

    swig_kpm_ind_msg_t ind;
    const kpm_ind_data_t* data = &rd->ind.kpm.ind;

    // Header'dan timestamp'i al
    if (data->hdr.type == FORMAT_1_INDICATION_HEADER) {
        ind.tstamp = data->hdr.kpm_ric_ind_hdr_format_1.collectStartTime;
    }

    // DEBUG: Add comprehensive KPM indication processing debugging
    //printf("=== SWIG-DEBUG: KPM Indication Processing ===\n");
    //printf("  - Message type: %d\n", data->msg.type);
    //printf("  - Header type: %d\n", data->hdr.type);

    // Gelen mesaj Format 1 mi kontrol et (Cell-Level)
    if (data->msg.type == FORMAT_1_INDICATION_MESSAGE) {
        kpm_ind_msg_format_1_t const* msg_frm_1 = &data->msg.frm_1;
        
        //printf("  - Format 1 indication message detected\n");
        //printf("  - Measurement data list length: %zu\n", msg_frm_1->meas_data_lst_len);
        //printf("  - Measurement info list length: %zu\n", msg_frm_1->meas_info_lst_len);

        for (size_t j = 0; j < msg_frm_1->meas_data_lst_len; j++) {
            //printf("  - Processing measurement data item %zu/%zu\n", j+1, msg_frm_1->meas_data_lst_len);
            //printf("    - Measurement record length: %zu\n", msg_frm_1->meas_data_lst[j].meas_record_len);
            
            for (size_t z = 0; z < msg_frm_1->meas_data_lst[j].meas_record_len; z++) {
                //printf("    - Processing record %zu/%zu\n", z+1, msg_frm_1->meas_data_lst[j].meas_record_len);
                
                if (msg_frm_1->meas_info_lst_len > z) {
                    // Metrik ismini al
                    const meas_info_format_1_lst_t* info = &msg_frm_1->meas_info_lst[z];
                    //printf("      - Measurement info available\n");
                    //printf("      - Measurement type: %d\n", info->meas_type.type);
                    
                    if (info->meas_type.type == meas_type_t::NAME_MEAS_TYPE) {
                        std::string meas_name((char*)info->meas_type.name.buf, info->meas_type.name.len);
                        //printf("      - Metric name: '%s' (length: %zu)\n", meas_name.c_str(), info->meas_type.name.len);

                        // Değeri al
                        const meas_record_lst_t* record = &msg_frm_1->meas_data_lst[j].meas_record_lst[z];
                        //printf("      - Record value type: %d\n", record->value);
                        
                        if (record->value == INTEGER_MEAS_VALUE) {
                            //printf("      - Adding integer metric: %s = %u\n", meas_name.c_str(), record->int_val);
                            ind.integer_metrics.push_back({meas_name, record->int_val});
                        } else if (record->value == REAL_MEAS_VALUE) {
                            //printf("      - Adding real metric: %s = %f\n", meas_name.c_str(), record->real_val);
                            ind.real_metrics.push_back({meas_name, record->real_val});
                        } else {
                            //printf("      - Unknown measurement value type: %d\n", record->value);
                        }
                    } else {
                        //printf("      - Non-name measurement type: %d\n", info->meas_type.type);
                    }
                } else {
                    //printf("      - No measurement info available for record %zu\n", z);
                }
            }
        }
        
        //printf("  - Final metric counts: integer=%zu, real=%zu\n", ind.integer_metrics.size(), ind.real_metrics.size());
    } 
    // ADD FORMAT 3 SUPPORT (UE-Level with Format 1 inside)
    else if (data->msg.type == FORMAT_3_INDICATION_MESSAGE) {
        kpm_ind_msg_format_3_t const* msg_frm_3 = &data->msg.frm_3;
        
        //printf("  - Format 3 indication message detected (UE-Level)\n");
        //printf("  - UE measurement report list length: %zu\n", msg_frm_3->ue_meas_report_lst_len);
        
        // Iterate through each UE
        for (size_t i = 0; i < msg_frm_3->ue_meas_report_lst_len; i++) {
            //printf("  - Processing UE %zu/%zu\n", i+1, msg_frm_3->ue_meas_report_lst_len);
            
            // Get the Format 1 message for this UE
            kpm_ind_msg_format_1_t const* msg_frm_1 = &msg_frm_3->meas_report_per_ue[i].ind_msg_format_1;
            
            //printf("    - UE Format 1 measurement data list length: %zu\n", msg_frm_1->meas_data_lst_len);
            //printf("    - UE Format 1 measurement info list length: %zu\n", msg_frm_1->meas_info_lst_len);
            
            // Process Format 1 message for this UE (same logic as Format 1 processing)
            for (size_t j = 0; j < msg_frm_1->meas_data_lst_len; j++) {
                //printf("    - Processing UE measurement data item %zu/%zu\n", j+1, msg_frm_1->meas_data_lst_len);
                //printf("      - UE measurement record length: %zu\n", msg_frm_1->meas_data_lst[j].meas_record_len);
                
                for (size_t z = 0; z < msg_frm_1->meas_data_lst[j].meas_record_len; z++) {
                    //printf("      - Processing UE record %zu/%zu\n", z+1, msg_frm_1->meas_data_lst[j].meas_record_len);
                    
                    if (msg_frm_1->meas_info_lst_len > z) {
                        // Metrik ismini al
                        const meas_info_format_1_lst_t* info = &msg_frm_1->meas_info_lst[z];
                        //printf("        - UE measurement info available\n");
                        //printf("        - UE measurement type: %d\n", info->meas_type.type);
                        
                        if (info->meas_type.type == meas_type_t::NAME_MEAS_TYPE) {
                            std::string meas_name((char*)info->meas_type.name.buf, info->meas_type.name.len);
                            //printf("        - UE metric name: '%s' (length: %zu)\n", meas_name.c_str(), info->meas_type.name.len);

                            // Değeri al
                            const meas_record_lst_t* record = &msg_frm_1->meas_data_lst[j].meas_record_lst[z];
                            //printf("        - UE record value type: %d\n", record->value);
                            
                            if (record->value == INTEGER_MEAS_VALUE) {
                                //printf("        - Adding UE integer metric: %s = %u\n", meas_name.c_str(), record->int_val);
                                ind.integer_metrics.push_back({meas_name, record->int_val});
                            } else if (record->value == REAL_MEAS_VALUE) {
                                //printf("        - Adding UE real metric: %s = %f\n", meas_name.c_str(), record->real_val);
                                ind.real_metrics.push_back({meas_name, record->real_val});
                            } else {
                                //printf("        - Unknown UE measurement value type: %d\n", record->value);
                            }
                        } else {
                            //printf("        - Non-name UE measurement type: %d\n", info->meas_type.type);
                        }
                    } else {
                        //printf("        - No UE measurement info available for record %zu\n", z);
                    }
                }
            }
        }
        
        //printf("  - Final UE metric counts: integer=%zu, real=%zu\n", ind.integer_metrics.size(), ind.real_metrics.size());
    } 
    else {
        //printf("  - Unsupported indication message format (type: %d)\n", data->msg.type);
    }

#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

    hndlr_kpm_cb->handle(&ind);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif
}
// Python'dan çağrılacak ana abonelik fonksiyonu.
// Python'dan çağrılacak ana abonelik fonksiyonu (GÜVENLİ VERSİYON).
int report_kpm_sm(global_e2_node_id_t* id, kpm_sub_data_t* kpm_sub, kpm_cb* handler)
{
  printf("\n=== [SDK-DEBUG] report_kpm_sm START ===\n");
  printf("[SDK-DEBUG] Input parameters:\n");
  printf("[SDK-DEBUG]   - id: %p\n", (void*)id);
  printf("[SDK-DEBUG]   - kpm_sub: %p\n", (void*)kpm_sub);
  printf("[SDK-DEBUG]   - handler: %p\n", (void*)handler);
  
  assert(id != NULL);
  assert(kpm_sub != NULL);
  assert(handler != NULL);

  hndlr_kpm_cb = handler;
  printf("[SDK-DEBUG] Set handler successfully\n");
  
  // Debug the subscription data structure
  printf("[SDK-DEBUG] Subscription data structure details:\n");
  printf("[SDK-DEBUG]   - Event trigger type: %d\n", kpm_sub->ev_trg_def.type);
  printf("[SDK-DEBUG]   - Event trigger period: %u ms\n", kpm_sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms);
  printf("[SDK-DEBUG]   - Action definition count: %zu\n", kpm_sub->sz_ad);
  if (kpm_sub->ad != NULL) {
    printf("[SDK-DEBUG]   - Action definition type: %d\n", kpm_sub->ad[0].type);
    if (kpm_sub->ad[0].type == FORMAT_4_ACTION_DEFINITION) {
      printf("[SDK-DEBUG]   - Format 4 matching conditions: %zu\n", kpm_sub->ad[0].frm_4.matching_cond_lst_len);
      printf("[SDK-DEBUG]   - Format 4 measurements: %zu\n", kpm_sub->ad[0].frm_4.action_def_format_1.meas_info_lst_len);
      printf("[SDK-DEBUG]   - Format 4 granularity: %u ms\n", kpm_sub->ad[0].frm_4.action_def_format_1.gran_period_ms);
    }
  }
  
  printf("[SDK-DEBUG] Calling report_sm_xapp_api with SM_KPM_ID=%d...\n", SM_KPM_ID);
  
  // Python'dan gelen hazır abonelik mesajını doğrudan C API'sine iletiyoruz.
  // C++ tarafında hafıza yönetimi veya struct oluşturma yok.
  sm_ans_xapp_t ans = report_sm_xapp_api(id, SM_KPM_ID, kpm_sub, sm_cb_kpm);
  
  printf("[SDK-DEBUG] report_sm_xapp_api returned:\n");
  printf("[SDK-DEBUG]   - success: %s\n", ans.success ? "true" : "false");
  printf("[SDK-DEBUG]   - handle: %d\n", ans.u.handle);
  
  assert(ans.success == true);

  printf("=== [SDK-DEBUG] report_kpm_sm END ===\n\n");
  return ans.u.handle;
}

// Aboneliği silme fonksiyonu.
void rm_report_kpm_sm(int handler)
{
#ifdef XAPP_LANG_PYTHON
    PyGILState_STATE gstate;
    gstate = PyGILState_Ensure();
#endif

  rm_report_sm_xapp_api(handler);

#ifdef XAPP_LANG_PYTHON
    PyGILState_Release(gstate);
#endif
}

void setup_kpm_subscription_event(kpm_sub_data_t* sub, int period_ms)
{
  assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");

  // Doğrudan 'sub' içindeki 'ev_trg_def' alanına erişiyoruz.
  sub->ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
  sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = period_ms;
}

void setup_kpm_subscription_action(kpm_sub_data_t* sub)
{
    assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");

    // 1. Bir Action Definition olacağını belirt.
    sub->sz_ad = 1;
    sub->ad = (kpm_act_def_t*)calloc(1, sizeof(kpm_act_def_t));
    assert(sub->ad != NULL && "Action Definition için bellek ayrılamadı!");

    // 2. Action Definition'ın ilk (ve tek) elemanına eriş.
    kpm_act_def_t* act_def = &sub->ad[0];
    act_def->type = FORMAT_1_ACTION_DEFINITION; // Format 1 kullanıyoruz.
    
    // 3. İçindeki Format 1 yapısının alanlarını doldur.
    kpm_act_def_format_1_t* ad_frm_1 = &act_def->frm_1;

    // Ölçüm periyodunu (granularity) ayarlıyoruz. Bu önemli.
    ad_frm_1->gran_period_ms = 1000;

    // 4. En az bir tane "ölçüm bilgisi" listesi gerekiyor.
    ad_frm_1->meas_info_lst_len = 1;
    ad_frm_1->meas_info_lst = (meas_info_format_1_lst_t*)calloc(1, sizeof(meas_info_format_1_lst_t));
    assert(ad_frm_1->meas_info_lst != NULL && "Measurement Info List için bellek ayrılamadı!");

    // 5. Bu ölçüm bilgisinin tipini ve ismini belirtiyoruz.
    // Örnek olarak "RRU.PrbTotDl" (DL PRB Kullanımı) isteyelim.
    meas_info_format_1_lst_t* meas_item = &ad_frm_1->meas_info_lst[0];
    meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
    meas_item->meas_type.name = cp_str_to_ba("RRU.PrbTotDl");

    // 6. En az bir tane "etiket bilgisi" listesi gerekiyor.
    // "noLabel = true" diyerek etiket istemediğimizi belirtiyoruz.
    meas_item->label_info_lst_len = 1;
    meas_item->label_info_lst = (label_info_lst_t*)calloc(1, sizeof(label_info_lst_t));
    assert(meas_item->label_info_lst != NULL && "Label Info List için bellek ayrılamadı!");
    
    label_info_lst_t* label_item = &meas_item->label_info_lst[0];
    label_item->noLabel = (enum_value_e*)calloc(1, sizeof(enum_value_e));
    assert(label_item->noLabel != NULL && "noLabel için bellek ayrılamadı!");
    *label_item->noLabel = TRUE_ENUM_VALUE;
}

// swig_wrapper.cpp

void add_kpm_action_def_cell_level(kpm_sub_data_t* sub, const char* meas_name)
{
    assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");
    assert(meas_name != NULL && "Ölçüm ismi NULL olamaz!");

    // Eğer Action Definition (ad) henüz oluşturulmadıysa, şimdi oluştur.
    if (sub->sz_ad == 0) {
        sub->sz_ad = 1;
        sub->ad = (kpm_act_def_t*)calloc(1, sizeof(kpm_act_def_t));
        assert(sub->ad != NULL);
        sub->ad[0].type = FORMAT_1_ACTION_DEFINITION;
        // DEĞİŞİKLİK: Granularity'yi Event Trigger periyoduna eşitlemek genel bir pratiktir.
        sub->ad[0].frm_1.gran_period_ms = sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms;
    }

    kpm_act_def_format_1_t* ad_frm_1 = &sub->ad[0].frm_1;
    
    size_t old_len = ad_frm_1->meas_info_lst_len;
    size_t new_len = old_len + 1;

    // realloc yerine geçici bir pointer kullanmak daha güvenlidir.
    meas_info_format_1_lst_t* new_list = (meas_info_format_1_lst_t*)realloc(ad_frm_1->meas_info_lst, new_len * sizeof(meas_info_format_1_lst_t));
    assert(new_list != NULL && "meas_info_lst için realloc başarısız!");
    ad_frm_1->meas_info_lst = new_list;
    ad_frm_1->meas_info_lst_len = new_len;

    // Yeni eleman için ayrılan belleği sıfırla (iyi bir pratik).
    meas_info_format_1_lst_t* meas_item = &ad_frm_1->meas_info_lst[old_len];
    memset(meas_item, 0, sizeof(meas_info_format_1_lst_t));

    // Ölçüm adını ayarla
    meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE; // C++11 sonrası `meas_type_t::NAME_MEAS_TYPE` yerine C stili
    meas_item->meas_type.name = cp_str_to_ba(meas_name);

    // Etiket (label) bilgisini ayarla (etiket yok diyoruz)
    meas_item->label_info_lst_len = 1;
    meas_item->label_info_lst = (label_info_lst_t*)calloc(1, sizeof(label_info_lst_t));
    assert(meas_item->label_info_lst != NULL);
    
    meas_item->label_info_lst[0].noLabel = (enum_value_e*)calloc(1, sizeof(enum_value_e));
    assert(meas_item->label_info_lst[0].noLabel != NULL);
    *meas_item->label_info_lst[0].noLabel = TRUE_ENUM_VALUE;
}

#include <set>
#include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/kpm_ric_info/kpm_ran_function_def.h" // <- Senin bulduğun dosya!
#include "../../sm/kpm_sm/kpm_sm_v03.00/kpm_sm_id.h"

// Helper functions from working C xApp
static bool eq_sm(sm_ran_function_t const* elem, int const id) {
  printf("[SDK-DEBUG] eq_sm called: elem->id=%d, looking for id=%d\n", elem->id, id);
  if (elem->id == id) {
      printf("[SDK-DEBUG] eq_sm: MATCH found!\n");
      return true;
  }
  printf("[SDK-DEBUG] eq_sm: No match\n");
  return false;
}

static size_t find_sm_idx(sm_ran_function_t* rf, size_t sz, bool (*f)(sm_ran_function_t const*, int const), int const id) {
  printf("[SDK-DEBUG] find_sm_idx called with sz=%zu, looking for id=%d\n", sz, id);
  
  for (size_t i = 0; i < sz; i++) {
      printf("[SDK-DEBUG] Checking RAN function %zu: id=%d\n", i, rf[i].id);
      if (f(&rf[i], id)) {
          printf("[SDK-DEBUG] Found matching RAN function at index %zu\n", i);
          return i;
      }
  }
  printf("[SDK-DEBUG] ERROR: SM ID %d could not be found in the RAN Function List!\n", id);
  assert(0 != 0 && "SM ID could not be found in the RAN Function List");
  return 0; // Never reached
}

static e2_node_connected_xapp_t* get_e2_node_by_id(global_e2_node_id_t* node_id) {
  printf("[SDK-DEBUG] get_e2_node_by_id called with node_id: %p\n", (void*)node_id);
  
  // This function should get the node from the connected nodes list
  // You may need to implement this based on your current node management
  e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
  printf("[SDK-DEBUG] Found %d connected nodes\n", nodes.len);
  
  for (size_t i = 0; i < nodes.len; ++i) {
      printf("[SDK-DEBUG] Checking node %zu...\n", i);
      if (eq_global_e2_node_id(&nodes.n[i].id, node_id)) {
          printf("[SDK-DEBUG] Found matching node at index %zu\n", i);
          return &nodes.n[i];
      }
  }
  printf("[SDK-DEBUG] No matching node found!\n");
  return NULL;
}
// Copy EXACTLY from working C xApp
static test_info_lst_t filter_predicate(test_cond_type_e type, test_cond_e cond, int value) {
  printf("[SDK-DEBUG] filter_predicate called with type=%d, cond=%d, value=%d\n", type, cond, value);
  
  test_info_lst_t dst;
  memset(&dst, 0, sizeof(dst));

  dst.test_cond_type = type;
  // It can only be TRUE_TEST_COND_TYPE so it does not matter the type
  // but ugly ugly...
  dst.S_NSSAI = TRUE_TEST_COND_TYPE;
  printf("[SDK-DEBUG] Set test_cond_type=%d, S_NSSAI=%d\n", dst.test_cond_type, dst.S_NSSAI);

  // Allocate memory for test_cond and set its value
  dst.test_cond = (test_cond_e*)calloc(1, sizeof(test_cond_e));
  assert(dst.test_cond != NULL && "Memory allocation failed for test_cond");
  *dst.test_cond = cond;
  printf("[SDK-DEBUG] Allocated test_cond at %p, value=%d\n", (void*)dst.test_cond, *dst.test_cond);

  // Allocate memory for test_cond_value
  dst.test_cond_value = (test_cond_value_t*)calloc(1, sizeof(test_cond_value_t));
  assert(dst.test_cond_value != NULL && "Memory allocation failed for test_cond_value");
  dst.test_cond_value->type = INTEGER_TEST_COND_VALUE;
  printf("[SDK-DEBUG] Allocated test_cond_value at %p, type=%d\n", (void*)dst.test_cond_value, dst.test_cond_value->type);

  // Allocate memory for int_value and set its value (like working C xApp)
  dst.test_cond_value->int_value = (int64_t*)calloc(1, sizeof(int64_t));
  assert(dst.test_cond_value->int_value != NULL && "Memory allocation failed for int_value");
  *dst.test_cond_value->int_value = value;
  printf("[SDK-DEBUG] Set int_value: %ld\n", *dst.test_cond_value->int_value);
  
  printf("[SDK-DEBUG] filter_predicate completed successfully\n");
  return dst;
}

// Copy EXACTLY from working C xApp
static label_info_lst_t fill_kpm_label(void) {
  printf("[SDK-DEBUG] fill_kpm_label called\n");
  
  label_info_lst_t label_item;
  memset(&label_item, 0, sizeof(label_item));

  label_item.noLabel = (enum_value_e*)ecalloc(1, sizeof(enum_value_e));
  *label_item.noLabel = TRUE_ENUM_VALUE;
  
  printf("[SDK-DEBUG] Created label_item with noLabel at %p, value=%d\n", 
         (void*)label_item.noLabel, *label_item.noLabel);

  return label_item;
}

// Copy EXACTLY from working C xApp
static byte_array_t copy_byte_array(byte_array_t const* src) {
  byte_array_t dst;
  memset(&dst, 0, sizeof(dst));
  if (src != NULL && src->len > 0) {
      dst.len = src->len;
      dst.buf = (uint8_t*)calloc(dst.len, sizeof(uint8_t));
      assert(dst.buf != NULL && "Memory exhausted");
      memcpy(dst.buf, src->buf, src->len);
  }
  return dst;
}

// Copy EXACTLY from working C xApp
// static kpm_act_def_format_1_t fill_act_def_frm_1(ric_report_style_item_t const* report_item) {
//   assert(report_item != NULL);

//   kpm_act_def_format_1_t ad_frm_1;
//   memset(&ad_frm_1, 0, sizeof(ad_frm_1));

//   size_t const sz = report_item->meas_info_for_action_lst_len;

//   // [1, 65535]
//   ad_frm_1.meas_info_lst_len = sz;
//   ad_frm_1.meas_info_lst = (meas_info_format_1_lst_t*)calloc(sz, sizeof(meas_info_format_1_lst_t));
//   assert(ad_frm_1.meas_info_lst != NULL && "Memory exhausted");

//   for (size_t i = 0; i < sz; i++) {
//       meas_info_format_1_lst_t* meas_item = &ad_frm_1.meas_info_lst[i];
//       // 8.3.9 - Measurement Name - EXACTLY like working C xApp
//       meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;  // 0 = NAME_MEAS_TYPE
//       meas_item->meas_type.name = copy_byte_array(&report_item->meas_info_for_action_lst[i].name);

//       // [1, 2147483647] - 8.3.11
//       meas_item->label_info_lst_len = 1;
//       meas_item->label_info_lst = (label_info_lst_t*)ecalloc(1, sizeof(label_info_lst_t));
//       meas_item->label_info_lst[0] = fill_kpm_label();
//   }

//   // 8.3.8 [0, 4294967295] - EXACTLY like working C xApp
//   ad_frm_1.gran_period_ms = 1000;  // Same as working C xApp period_ms

//   // 8.3.20 - OPTIONAL
//   ad_frm_1.cell_global_id = NULL;

// #if defined KPM_V2_03 || defined KPM_V3_00
//   // [0, 65535]
//   ad_frm_1.meas_bin_range_info_lst_len = 0;
//   ad_frm_1.meas_bin_info_lst = NULL;
// #endif

//   return ad_frm_1;
// }

// Function pointer array - EXACTLY like working C xApp
// typedef kpm_act_def_t (*fill_kpm_act_def)(ric_report_style_item_t const* report_item);

// static fill_kpm_act_def get_kpm_act_def[END_RIC_SERVICE_REPORT] = {
//   NULL,
//   NULL,
//   NULL,
//   create_action_definition_from_report_style,  // Our function
//   NULL,
// };

// Function to create KPM subscription using E2 node's reported capabilities (SAMPLE XAPP APPROACH)
kpm_sub_data_t* create_kpm_subscription_from_node_capabilities(global_e2_node_id_t* node_id) {
  printf("\n=== [SDK-DEBUG] create_kpm_subscription_from_node_capabilities START (SAMPLE XAPP APPROACH) ===\n");
  printf("[SDK-DEBUG] Input node_id: %p\n", (void*)node_id);
  
  e2_node_connected_xapp_t* node = get_e2_node_by_id(node_id);
  if (node == NULL) {
    printf("[SDK-DEBUG] ERROR: Node not found!\n");
    return NULL;
  }
  printf("[SDK-DEBUG] Found node with %zu RAN functions\n", node->len_rf);

  int const KPM_ran_function = 2;
  size_t const idx = find_sm_idx(node->rf, node->len_rf, eq_sm, KPM_ran_function);
  printf("[SDK-DEBUG] Found KPM RAN function at index %zu\n", idx);
  
  if (node->rf[idx].defn.kpm.ric_report_style_list == NULL) {
    printf("[SDK-DEBUG] ERROR: ric_report_style_list is NULL!\n");
    return NULL;
  }
  printf("[SDK-DEBUG] ric_report_style_list found with %zu items\n", 
         node->rf[idx].defn.kpm.sz_ric_report_style_list);

  // Create subscription using the ACTUAL report style from node capabilities
  ric_report_style_item_t* const report_item = &node->rf[idx].defn.kpm.ric_report_style_list[0];
  ric_service_report_e const report_style_type = report_item->report_style_type;
  
  printf("[SDK-DEBUG] Report item details:\n");
  printf("[SDK-DEBUG]   - report_style_type: %d\n", report_style_type);
  printf("[SDK-DEBUG]   - act_def_format_type: %d\n", report_item->act_def_format_type);
  printf("[SDK-DEBUG]   - meas_info_for_action_lst_len: %zu\n", report_item->meas_info_for_action_lst_len);
  
  // Use the EXACT same logic as C xApp
  kpm_sub_data_t* kpm_sub = (kpm_sub_data_t*)calloc(1, sizeof(kpm_sub_data_t));
  printf("[SDK-DEBUG] Allocated kpm_sub at %p\n", (void*)kpm_sub);
  
  // Event trigger
  kpm_sub->ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
  kpm_sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = 100; // Same as C xApp
  printf("[SDK-DEBUG] Set event trigger: type=%d, period=%u ms\n", 
         kpm_sub->ev_trg_def.type, 
         kpm_sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms);
  
  // Action definition using node capabilities
  kpm_sub->sz_ad = 1;
  kpm_sub->ad = (kpm_act_def_t*)calloc(1, sizeof(kpm_act_def_t));
  printf("[SDK-DEBUG] Allocated action definition array at %p\n", (void*)kpm_sub->ad);
  
  printf("[SDK-DEBUG] Calling create_action_definition_from_report_style...\n");
  *kpm_sub->ad = create_action_definition_from_report_style(report_item); // Use actual report item
  printf("[SDK-DEBUG] Action definition created successfully\n");
  
  printf("[SDK-DEBUG] Final subscription details:\n");
  printf("[SDK-DEBUG]   - Event trigger type: %d\n", kpm_sub->ev_trg_def.type);
  printf("[SDK-DEBUG]   - Event trigger period: %u ms\n", kpm_sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms);
  printf("[SDK-DEBUG]   - Action definition count: %zu\n", kpm_sub->sz_ad);
  printf("[SDK-DEBUG]   - Action definition type: %d\n", kpm_sub->ad[0].type);
  printf("=== [SDK-DEBUG] create_kpm_subscription_from_node_capabilities END (SAMPLE XAPP APPROACH) ===\n\n");
  
  return kpm_sub;
}

// Helper function to create action definition from report style
kpm_act_def_t create_action_definition_from_report_style(const ric_report_style_item_t* style) {
  printf("\n=== [SDK-DEBUG] create_action_definition_from_report_style START (SAMPLE XAPP APPROACH) ===\n");
  printf("[SDK-DEBUG] Input style pointer: %p\n", (void*)style);
  
  assert(style != NULL);
  assert(style->act_def_format_type == FORMAT_4_ACTION_DEFINITION);

  printf("[SDK-DEBUG] Style act_def_format_type: %d (FORMAT_4_ACTION_DEFINITION)\n", style->act_def_format_type);
  printf("[SDK-DEBUG] Style report_style_type: %d\n", style->report_style_type);
  printf("[SDK-DEBUG] Style meas_info_for_action_lst_len: %zu (will use ALL these metrics!)\n", style->meas_info_for_action_lst_len);

  kpm_act_def_t act_def = {.type = FORMAT_4_ACTION_DEFINITION};
  printf("[SDK-DEBUG] Created act_def with type: %d\n", act_def.type);

  // Fill matching condition - EXACTLY like working C xApp
  act_def.frm_4.matching_cond_lst_len = 1;
  printf("[SDK-DEBUG] Setting matching_cond_lst_len: %zu\n", act_def.frm_4.matching_cond_lst_len);
  
  act_def.frm_4.matching_cond_lst = (matching_condition_format_4_lst_t*)calloc(act_def.frm_4.matching_cond_lst_len, sizeof(matching_condition_format_4_lst_t));
  assert(act_def.frm_4.matching_cond_lst != NULL && "Memory exhausted");
  printf("[SDK-DEBUG] Allocated matching_cond_lst at: %p\n", (void*)act_def.frm_4.matching_cond_lst);
  
    // Use the EXACT same parameters as working C xApp (xapp_kpm_rc.c)
    test_cond_type_e const type = S_NSSAI_TEST_COND_TYPE;  // Same as working C xApp
    test_cond_e const condition = EQUAL_TEST_COND;         // Same as working C xApp  
    int const value = 1;                                    // Same as working C xApp
    
    printf("[SDK-DEBUG] Creating filter_predicate with:\n");
    printf("[SDK-DEBUG]   - type: %d (S_NSSAI_TEST_COND_TYPE)\n", type);
    printf("[SDK-DEBUG]   - condition: %d (EQUAL_TEST_COND)\n", condition);
    printf("[SDK-DEBUG]   - value: %d\n", value);
    
  act_def.frm_4.matching_cond_lst[0].test_info_lst = filter_predicate(type, condition, value);
  printf("[SDK-DEBUG] Created test_info_lst for matching condition\n");

  // Fill Action Definition Format 1 - Use SAMPLE XAPP APPROACH
  // Use the EXACT same logic as the working Orange C xApp
  act_def.frm_4.action_def_format_1.gran_period_ms = 100;  // Same as sample xApp (100ms)
  act_def.frm_4.action_def_format_1.meas_info_lst_len = style->meas_info_for_action_lst_len;  // Use actual count from RAN function
  printf("[SDK-DEBUG] Setting action_def_format_1 (SAMPLE XAPP APPROACH):\n");
  printf("[SDK-DEBUG]   - gran_period_ms: %u (same as sample xApp)\n", act_def.frm_4.action_def_format_1.gran_period_ms);
  printf("[SDK-DEBUG]   - meas_info_lst_len: %zu (from RAN function)\n", act_def.frm_4.action_def_format_1.meas_info_lst_len);
  
  act_def.frm_4.action_def_format_1.meas_info_lst = (meas_info_format_1_lst_t*)calloc(style->meas_info_for_action_lst_len, sizeof(meas_info_format_1_lst_t));
  assert(act_def.frm_4.action_def_format_1.meas_info_lst != NULL && "Memory exhausted");
  printf("[SDK-DEBUG] Allocated meas_info_lst at: %p for %zu measurements\n", (void*)act_def.frm_4.action_def_format_1.meas_info_lst, style->meas_info_for_action_lst_len);
  
  // Use SAMPLE XAPP APPROACH - iterate through all metrics from RAN function definition
  for (size_t i = 0; i < style->meas_info_for_action_lst_len; ++i) {
    meas_info_format_1_lst_t* meas_item = &act_def.frm_4.action_def_format_1.meas_info_lst[i];
    
    // Use the EXACT same logic as sample xApp (line 649 in xapp_es_with_cell_util.c)
    meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
    meas_item->meas_type.name = copy_byte_array(&style->meas_info_for_action_lst[i].name);
    
    printf("[SDK-DEBUG] Created measurement item %zu (SAMPLE XAPP APPROACH):\n", i);
    printf("[SDK-DEBUG]   - meas_type.type: %d (NAME_MEAS_TYPE)\n", meas_item->meas_type.type);
    printf("[SDK-DEBUG]   - meas_type.name.buf: %p\n", (void*)meas_item->meas_type.name.buf);
    printf("[SDK-DEBUG]   - meas_type.name.len: %zu\n", meas_item->meas_type.name.len);
    if (meas_item->meas_type.name.buf) {
      printf("[SDK-DEBUG]   - meas_type.name content: \"%.*s\" (from RAN function!)\n", 
             (int)meas_item->meas_type.name.len, meas_item->meas_type.name.buf);
    }
    
    // Add label information (same as sample xApp)
    meas_item->label_info_lst_len = 1;
    meas_item->label_info_lst = (label_info_lst_t*)ecalloc(1, sizeof(label_info_lst_t));
    meas_item->label_info_lst[0] = fill_kpm_label();
    printf("[SDK-DEBUG] Created label info for measurement %zu with len: %zu\n", i, meas_item->label_info_lst_len);
  }
  
  // Optional fields
  act_def.frm_4.action_def_format_1.cell_global_id = NULL;
  act_def.frm_4.action_def_format_1.meas_bin_range_info_lst_len = 0;
  act_def.frm_4.action_def_format_1.meas_bin_info_lst = NULL;
  
  printf("[SDK-DEBUG] Set optional fields to NULL/0\n");
  
  // DEBUG: Print action definition details (SAMPLE XAPP APPROACH)
  printf("[SDK-DEBUG] Final action definition summary (SAMPLE XAPP APPROACH):\n");
  printf("[SDK-DEBUG]   - Type: %d (FORMAT_4_ACTION_DEFINITION)\n", act_def.type);
  printf("[SDK-DEBUG]   - Matching conditions: %zu\n", act_def.frm_4.matching_cond_lst_len);
  printf("[SDK-DEBUG]   - Measurements: %zu (from RAN function definition!)\n", act_def.frm_4.action_def_format_1.meas_info_lst_len);
  printf("[SDK-DEBUG]   - Granularity: %u ms (same as sample xApp)\n", act_def.frm_4.action_def_format_1.gran_period_ms);
  printf("[SDK-DEBUG]   - Test condition type: S_NSSAI_TEST_COND_TYPE\n");
  printf("[SDK-DEBUG]   - Test condition: EQUAL_TEST_COND\n");
  printf("[SDK-DEBUG]   - Test condition value: 1\n");
  printf("[SDK-DEBUG]   - Using ACTUAL metric names from RAN function definition!\n");
  printf("=== [SDK-DEBUG] create_action_definition_from_report_style END ===\n\n");

  return act_def;
}

std::vector<std::string> get_kpm_metrics(global_e2_node_id_t* id) {
    // ================= DEBUG BAŞLANGIÇ =================
    std::cout << "\n\n\033[94m[SDK-DEBUG] >>> get_kpm_metrics fonksiyonu çağrıldı." << std::endl;
    // =================================================

    std::set<std::string> metrics_set;
    e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();

    // ================= DEBUG =================
    std::cout << "[SDK-DEBUG] e2_nodes_xapp_api() " << nodes.len << " adet E2 Node döndürdü." << std::endl;
    // ===========================================
    
    for (size_t i = 0; i < nodes.len; ++i) {
        if (eq_global_e2_node_id(&nodes.n[i].id, id)) {
            e2_node_connected_xapp_t* node = &nodes.n[i];

            // ================= DEBUG =================
            std::cout << "[SDK-DEBUG] Aranan E2 Node bulundu. Bu node " << node->len_rf << " adet RAN Fonksiyonu destekliyor." << std::endl;
            // ===========================================
            
            for (size_t j = 0; j < node->len_rf; ++j) {
                // ================= DEBUG =================
                std::cout << "[SDK-DEBUG]   - RAN Fonksiyonu inceleniyor, ID: " << node->rf[j].id << std::endl;
                // ===========================================

                if (node->rf[j].id == SM_KPM_ID) {
                    // ================= DEBUG =================
                    std::cout << "[SDK-DEBUG]   ---> KPM Fonksiyonu (ID=" << SM_KPM_ID << ") bulundu!" << std::endl;
                    // ===========================================

                    kpm_ran_function_def_t* kpm_def = &node->rf[j].defn.kpm;
                    
                    // ================= DEBUG =================
                    std::cout << "[SDK-DEBUG]   ---> Gelen menüdeki Rapor Stili sayısı: " << kpm_def->sz_ric_report_style_list << std::endl;
                    // ===========================================
                    
                    for (size_t k = 0; k < kpm_def->sz_ric_report_style_list; ++k) {
                        ric_report_style_item_t* style = &kpm_def->ric_report_style_list[k];
                        
                        // ================= DEBUG =================
                        std::cout << "[SDK-DEBUG]     -- Rapor Stili #" << k << " inceleniyor..." << std::endl;
                        std::cout << "[SDK-DEBUG]     -- Bu stildeki metrik sayısı: " << style->meas_info_for_action_lst_len << std::endl;
                        // ===========================================
                        
                        for (size_t l = 0; l < style->meas_info_for_action_lst_len; ++l) {
                            byte_array_t metric_name_ba = style->meas_info_for_action_lst[l].name;
                            std::string metric_name((char*)metric_name_ba.buf, metric_name_ba.len);
                            
                            // ================= DEBUG =================
                            std::cout << "[SDK-DEBUG]       -> Bulunan metrik: '" << metric_name << "' (Uzunluk: " << metric_name_ba.len << ")" << std::endl;
                            // ===========================================
                            
                            metrics_set.insert(metric_name);
                        }
                    }
                    goto cleanup;
                }
            }
        }
    }

cleanup:
    free_e2_node_arr_xapp(&nodes);
    std::vector<std::string> result(metrics_set.begin(), metrics_set.end());
    
    // ================= DEBUG =================
    std::cout << "[SDK-DEBUG] <<< get_kpm_metrics fonksiyonundan çıkılıyor. Toplam " << result.size() << " adet eşsiz metrik bulundu." << std::endl;
    std::cout << "\033[0m" << std::endl;
    // ===========================================

    return result;
}

// Add these functions at the end of swig_wrapper.cpp (after line 825)

// =============================================================================
// FORMAT 4 KPM FUNCTIONS
// =============================================================================

void add_kpm_action_def_format4(kpm_sub_data_t* sub) {
  assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");

  // Allocate action definition array if not already allocated
  if (sub->sz_ad == 0) {
    sub->sz_ad = 1;
    sub->ad = (kpm_act_def_t*)calloc(1, sizeof(kpm_act_def_t));
    assert(sub->ad != NULL && "Memory exhausted for action definition");
  }

  // Set action definition type to Format 4
  sub->ad[0].type = FORMAT_4_ACTION_DEFINITION;
  
  // Get the Format 4 action definition structure
  kpm_act_def_format_4_t* ad_frm_4 = &sub->ad[0].frm_4;

  // Initialize matching condition list (required for Format 4)
  ad_frm_4->matching_cond_lst_len = 1;
  ad_frm_4->matching_cond_lst = (matching_condition_format_4_lst_t*)calloc(1, sizeof(matching_condition_format_4_lst_t));
  assert(ad_frm_4->matching_cond_lst != NULL);

  // Create test condition for Format 4 (this is what the simulator expects)
  test_info_lst_t* test_info = &ad_frm_4->matching_cond_lst[0].test_info_lst;
  
  // Set test condition type (e.g., IsStat for statistical condition)
  test_info->test_cond_type = IsStat_TEST_COND_TYPE;
  test_info->IsStat = TRUE_TEST_COND_TYPE;
  
  // Set test condition expression (e.g., less than)
  test_info->test_cond = (test_cond_e*)malloc(sizeof(test_cond_e));
  *test_info->test_cond = LESSTHAN_TEST_COND;
  
  // Set test condition value
  test_info->test_cond_value = (test_cond_value_t*)malloc(sizeof(test_cond_value_t));
  test_info->test_cond_value->type = INTEGER_TEST_COND_VALUE;
  test_info->test_cond_value->int_value = (int64_t*)malloc(sizeof(int64_t));
  *test_info->test_cond_value->int_value = 40; // Example threshold value
  
  ad_frm_4->matching_cond_lst[0].logical_OR = NULL; // Optional

  // Initialize the embedded Format 1 action definition
  ad_frm_4->action_def_format_1.gran_period_ms = 1000;  // Default 1 second granularity
  ad_frm_4->action_def_format_1.meas_info_lst_len = 0; // Will be populated by add_kpm_action_def_cell_level
  ad_frm_4->action_def_format_1.meas_info_lst = NULL;
  ad_frm_4->action_def_format_1.cell_global_id = NULL; // Optional
  ad_frm_4->action_def_format_1.meas_bin_range_info_lst_len = 0; // Optional
  ad_frm_4->action_def_format_1.meas_bin_info_lst = NULL; // Optional
}

void set_kpm_threshold_operator(kpm_sub_data_t* sub, int operator_type)
{
    assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");
    assert(sub->sz_ad > 0 && "Action Definition bulunamadı!");
    assert(sub->ad != NULL && "Action Definition array not allocated!");
    assert(sub->ad[0].type == FORMAT_4_ACTION_DEFINITION && "Format 4 Action Definition değil!");

    kpm_act_def_format_4_t* ad_frm_4 = &sub->ad[0].frm_4;
    
    if (ad_frm_4->matching_cond_lst_len > 0) {
        // Set test condition based on operator type
        switch (operator_type) {
            case 0: // equal
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond = (test_cond_e*)malloc(sizeof(test_cond_e));
                *ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond = EQUAL_TEST_COND;
                break;
            case 1: // greater than
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond = (test_cond_e*)malloc(sizeof(test_cond_e));
                *ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond = GREATERTHAN_TEST_COND;
                break;
            case 2: // less than
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond = (test_cond_e*)malloc(sizeof(test_cond_e));
                *ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond = LESSTHAN_TEST_COND;
                break;
            default:
                assert(0 && "Geçersiz operator type!");
        }
    }
}

void set_kpm_threshold_value(kpm_sub_data_t* sub, int threshold_val)
{
    assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");
    assert(sub->sz_ad > 0 && "Action Definition bulunamadı!");
    assert(sub->ad != NULL && "Action Definition array not allocated!");
    assert(sub->ad[0].type == FORMAT_4_ACTION_DEFINITION && "Format 4 Action Definition değil!");

    kpm_act_def_format_4_t* ad_frm_4 = &sub->ad[0].frm_4;
    
    if (ad_frm_4->matching_cond_lst_len > 0) {
        // Set test condition value
        ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value = (test_cond_value_t*)malloc(sizeof(test_cond_value_t));
        ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value->type = INTEGER_TEST_COND_VALUE;
        ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value->int_value = (int64_t*)malloc(sizeof(int64_t));
        *ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value->int_value = threshold_val;
    }
}

void add_kpm_test_condition(kpm_sub_data_t* sub, int test_condition, int threshold_value)
{
    assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");
    assert(sub->sz_ad > 0 && "Action Definition bulunamadı!");
    assert(sub->ad != NULL && "Action Definition array not allocated!");
    assert(sub->ad[0].type == FORMAT_4_ACTION_DEFINITION && "Format 4 Action Definition değil!");

    kpm_act_def_format_4_t* ad_frm_4 = &sub->ad[0].frm_4;
    
    if (ad_frm_4->matching_cond_lst_len > 0) {
        // Set test condition type based on input - match C xApp behavior
        switch (test_condition) {
            case 0: // GBR
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_type = GBR_TEST_COND_TYPE;
                ad_frm_4->matching_cond_lst[0].test_info_lst.GBR = TRUE_TEST_COND_TYPE;
                break;
            case 1: // AMBR
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_type = AMBR_TEST_COND_TYPE;
                ad_frm_4->matching_cond_lst[0].test_info_lst.AMBR = TRUE_TEST_COND_TYPE;
                break;
            case 2: // IsStat - This is what the C xApp uses!
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_type = IsStat_TEST_COND_TYPE;
                ad_frm_4->matching_cond_lst[0].test_info_lst.IsStat = TRUE_TEST_COND_TYPE;
                break;
            default:
                // Default to IsStat like the C xApp
                ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_type = IsStat_TEST_COND_TYPE;
                ad_frm_4->matching_cond_lst[0].test_info_lst.IsStat = TRUE_TEST_COND_TYPE;
                break;
        }
        
        // Set threshold value
        ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value = (test_cond_value_t*)malloc(sizeof(test_cond_value_t));
        ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value->type = INTEGER_TEST_COND_VALUE;
        ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value->int_value = (int64_t*)malloc(sizeof(int64_t));
        *ad_frm_4->matching_cond_lst[0].test_info_lst.test_cond_value->int_value = threshold_value;
    }
}

// Update the existing add_kpm_action_def_cell_level function to support Format 4
void add_kpm_action_def_cell_level_format4(kpm_sub_data_t* sub, const char* meas_name) {
  assert(sub != NULL && "kpm_sub_data_t nesnesi NULL olamaz!");
  assert(meas_name != NULL && "Ölçüm ismi NULL olamaz!");
  assert(sub->sz_ad > 0 && "Action Definition bulunamadı!");
  assert(sub->ad != NULL && "Action Definition array not allocated!");
  assert(sub->ad[0].type == FORMAT_4_ACTION_DEFINITION && "Format 4 Action Definition değil!");

  kpm_act_def_format_4_t* ad_frm_4 = &sub->ad[0].frm_4;
  
  // Add measurement to the embedded Format 1 action definition
  size_t old_len = ad_frm_4->action_def_format_1.meas_info_lst_len;
  size_t new_len = old_len + 1;

  // realloc ile yeni ölçüm ekle
  meas_info_format_1_lst_t* new_list = (meas_info_format_1_lst_t*)realloc(
      ad_frm_4->action_def_format_1.meas_info_lst, 
      new_len * sizeof(meas_info_format_1_lst_t)
  );
  assert(new_list != NULL && "meas_info_lst için realloc başarısız!");
  ad_frm_4->action_def_format_1.meas_info_lst = new_list;
  ad_frm_4->action_def_format_1.meas_info_lst_len = new_len;

  // Yeni eleman için ayrılan belleği sıfırla
  meas_info_format_1_lst_t* meas_item = &ad_frm_4->action_def_format_1.meas_info_lst[old_len];
  memset(meas_item, 0, sizeof(meas_info_format_1_lst_t));

  // Ölçüm adını ayarla
  meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
  meas_item->meas_type.name = cp_str_to_ba(meas_name);

  // Etiket (label) bilgisini ayarla
  meas_item->label_info_lst_len = 1;
  meas_item->label_info_lst = (label_info_lst_t*)calloc(1, sizeof(label_info_lst_t));
  assert(meas_item->label_info_lst != NULL);
  
  meas_item->label_info_lst[0].noLabel = (enum_value_e*)calloc(1, sizeof(enum_value_e));
  *meas_item->label_info_lst[0].noLabel = TRUE_ENUM_VALUE;
}

// =============================================================================
// FORMAT 3 KPM FUNCTIONS (Per-UE Measurements)
// =============================================================================

void add_kpm_action_def_format3(kpm_sub_data_t* sub) {
  assert(sub != NULL && "kpm_sub_data_t cannot be NULL!");
  
  // Allocate action definition array if not already allocated
  if (sub->sz_ad == 0) {
    sub->sz_ad = 1;
    sub->ad = (kpm_act_def_t*)calloc(1, sizeof(kpm_act_def_t));
    assert(sub->ad != NULL && "Memory exhausted for action definition");
  }

  // Set action definition type to Format 3
  sub->ad[0].type = FORMAT_3_ACTION_DEFINITION;
  
  // Get the Format 3 action definition structure
  kpm_act_def_format_3_t* ad_frm_3 = &sub->ad[0].frm_3;

  // Initialize measurement information list for Format 3
  ad_frm_3->meas_info_lst_len = 0;
  ad_frm_3->meas_info_lst = NULL;
  
  // Initialize granularity period (100ms default)
  ad_frm_3->gran_period_ms = 100;
  
  // Initialize cell global ID (optional)
  ad_frm_3->cell_global_id = NULL;
  
  printf("[SDK-DEBUG] Format 3 action definition created successfully\n");
}

void add_kpm_action_def_ue_level_format3(kpm_sub_data_t* sub, const char* meas_name) {
  assert(sub != NULL && "kpm_sub_data_t cannot be NULL!");
  assert(meas_name != NULL && "Measurement name cannot be NULL!");
  assert(sub->sz_ad > 0 && "Action Definition not found!");
  assert(sub->ad != NULL && "Action Definition array not allocated!");
  assert(sub->ad[0].type == FORMAT_3_ACTION_DEFINITION && "Not a Format 3 Action Definition!");

  kpm_act_def_format_3_t* ad_frm_3 = &sub->ad[0].frm_3;
  
  // Add measurement to the Format 3 action definition
  size_t old_len = ad_frm_3->meas_info_lst_len;
  size_t new_len = old_len + 1;
  
  // Reallocate measurement info list
  ad_frm_3->meas_info_lst = (meas_info_format_3_lst_t*)realloc(
    ad_frm_3->meas_info_lst, 
    new_len * sizeof(meas_info_format_3_lst_t)
  );
  assert(ad_frm_3->meas_info_lst != NULL && "Memory exhausted for measurement info list");
  
  ad_frm_3->meas_info_lst_len = new_len;

  // Initialize new measurement item
  meas_info_format_3_lst_t* meas_item = &ad_frm_3->meas_info_lst[old_len];
  memset(meas_item, 0, sizeof(meas_info_format_3_lst_t));

  // Set measurement name
  meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
  meas_item->meas_type.name = cp_str_to_ba(meas_name);

  // Set matching condition list for Format 3 (required)
  meas_item->matching_cond_lst_len = 1;
  meas_item->matching_cond_lst = (matching_condition_format_3_lst_t*)calloc(1, sizeof(matching_condition_format_3_lst_t));
  assert(meas_item->matching_cond_lst != NULL);
  
  // Initialize matching condition (use IsStat for UE-level measurements)
  meas_item->matching_cond_lst[0].cond_type = matching_condition_format_3_lst_t::TEST_INFO;  // TEST_INFO enum value
  meas_item->matching_cond_lst[0].test_info_lst.test_cond_type = IsStat_TEST_COND_TYPE;
  meas_item->matching_cond_lst[0].test_info_lst.IsStat = TRUE_TEST_COND_TYPE;
  meas_item->matching_cond_lst[0].test_info_lst.test_cond = NULL;  // Optional
  meas_item->matching_cond_lst[0].test_info_lst.test_cond_value = NULL;  // Optional
  
  // Set bin range definition (optional)
  meas_item->bin_range_def = NULL;
  
  printf("[SDK-DEBUG] Added UE-level measurement '%s' to Format 3 action definition\n", meas_name);
}

// ============================================================================
// REPORT STYLE 4 FUNCTIONS FOR COMPREHENSIVE METRIC COLLECTION (ORANGE C XAPP STYLE)
// ============================================================================

// Helper function to create filter predicate (like Orange C xApp)
static test_info_lst_t create_filter_predicate(int test_cond_type, int test_cond, int value) {
  test_info_lst_t dst;
  memset(&dst, 0, sizeof(dst));
  
  dst.test_cond_type = (test_cond_type_e)test_cond_type;
  dst.IsStat = TRUE_TEST_COND_TYPE;
  
  // Allocate memory for test_cond and set its value
  dst.test_cond = (test_cond_e*)calloc(1, sizeof(test_cond_e));
  assert(dst.test_cond != NULL && "Memory allocation failed for test_cond");
  *dst.test_cond = (test_cond_e)test_cond;
  
  // Allocate memory for test_cond_value
  dst.test_cond_value = (test_cond_value_t*)calloc(1, sizeof(test_cond_value_t));
  assert(dst.test_cond_value != NULL && "Memory allocation failed for test_cond_value");
  dst.test_cond_value->type = INTEGER_TEST_COND_VALUE;
  
  // Allocate memory for int_value and set its value
  int64_t* int_value = (int64_t*)calloc(1, sizeof(int64_t));
  assert(int_value != NULL && "Memory allocation failed for int_value");
  *int_value = value;
  dst.test_cond_value->int_value = int_value;
  
  return dst;
}

// Helper function to fill KPM label (like Orange C xApp) - REMOVED DUPLICATE
// Using the original fill_kpm_label(void) function above

// Helper function to fill action definition format 1 (like Orange C xApp)
static kpm_act_def_format_1_t fill_act_def_frm_1_style4(ric_report_style_item_t const* report_item) {
  assert(report_item != NULL);
  
  kpm_act_def_format_1_t ad_frm_1;
  memset(&ad_frm_1, 0, sizeof(ad_frm_1));
  
  size_t const sz = report_item->meas_info_for_action_lst_len;
  
  // [1, 65535]
  ad_frm_1.meas_info_lst_len = sz;
  ad_frm_1.meas_info_lst = (meas_info_format_1_lst_t*)calloc(sz, sizeof(meas_info_format_1_lst_t));
  assert(ad_frm_1.meas_info_lst != NULL && "Memory exhausted");
  
  for (size_t i = 0; i < sz; i++) {
    meas_info_format_1_lst_t* meas_item = &ad_frm_1.meas_info_lst[i];
    
    // 8.3.9 - Measurement Name (use ALL available metrics from RAN function)
    meas_item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
    meas_item->meas_type.name = copy_byte_array(&report_item->meas_info_for_action_lst[i].name);
    
    // [1, 2147483647] - 8.3.11
    meas_item->label_info_lst_len = 1;
    meas_item->label_info_lst = (label_info_lst_t*)ecalloc(1, sizeof(label_info_lst_t));
    meas_item->label_info_lst[0] = fill_kpm_label();
  }
  
  // 8.3.8 [0, 4294967295] - Granularity period
  ad_frm_1.gran_period_ms = 100; // Same as Orange C xApp
  
  // 8.3.20 - OPTIONAL
  ad_frm_1.cell_global_id = NULL;
  
#if defined KPM_V2_03 || defined KPM_V3_00
  // [0, 65535]
  ad_frm_1.meas_bin_range_info_lst_len = 0;
  ad_frm_1.meas_bin_info_lst = NULL;
#endif
  
  return ad_frm_1;
}

// Helper function to fill report style 4 (like Orange C xApp)
static kpm_act_def_t fill_report_style_4_swig(ric_report_style_item_t const* report_item, int filter_type, int filter_value) {
  assert(report_item != NULL);
  assert(report_item->act_def_format_type == FORMAT_4_ACTION_DEFINITION);
  
  kpm_act_def_t act_def;
  memset(&act_def, 0, sizeof(act_def));
  act_def.type = FORMAT_4_ACTION_DEFINITION;
  
  // Fill matching condition
  // [1, 32768]
  act_def.frm_4.matching_cond_lst_len = 1;
  act_def.frm_4.matching_cond_lst = (matching_condition_format_4_lst_t*)calloc(act_def.frm_4.matching_cond_lst_len, sizeof(matching_condition_format_4_lst_t));
  assert(act_def.frm_4.matching_cond_lst != NULL && "Memory exhausted");
  
  // Use provided filter parameters (like Orange C xApp but configurable)
  act_def.frm_4.matching_cond_lst[0].test_info_lst = create_filter_predicate(filter_type, LESSTHAN_TEST_COND, filter_value);
  
  // Fill Action Definition Format 1
  // 8.2.1.2.1
  act_def.frm_4.action_def_format_1 = fill_act_def_frm_1_style4(report_item);
  
  return act_def;
}

// Helper function to generate KPM subscription (like Orange C xApp)
static kpm_sub_data_t gen_kpm_subs_style4(kpm_ran_function_def_t const* ran_func, int filter_type, int filter_value) {
  assert(ran_func != NULL);
  assert(ran_func->ric_event_trigger_style_list != NULL);
  
  kpm_sub_data_t kpm_sub;
  memset(&kpm_sub, 0, sizeof(kpm_sub));
  
  // Generate Event Trigger
  assert(ran_func->ric_event_trigger_style_list[0].format_type == FORMAT_1_RIC_EVENT_TRIGGER);
  kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
  kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = 100; // Same as Orange C xApp
  
  // Generate Action Definition
  kpm_sub.sz_ad = 1;
  kpm_sub.ad = (kpm_act_def_t*)calloc(kpm_sub.sz_ad, sizeof(kpm_act_def_t));
  assert(kpm_sub.ad != NULL && "Memory exhausted");
  
  // Use Report Style 4 (like Orange C xApp)
  ric_report_style_item_t* const report_item = &ran_func->ric_report_style_list[0];
  ric_service_report_e const report_style_type = report_item->report_style_type;
  
  if (report_style_type == 4) { // FORMAT_4_REPORT_STYLE
    *kpm_sub.ad = fill_report_style_4_swig(report_item, filter_type, filter_value);
  } else {
    // Fallback to default action definition
    *kpm_sub.ad = create_action_definition_from_report_style(report_item);
  }
  
  return kpm_sub;
}

// Main function to create KPM subscription with Report Style 4 and ALL available metrics
kpm_sub_data_t* create_kpm_subscription_style_4_all_metrics(global_e2_node_id_t* node_id) {
  printf("\n=== [SDK-DEBUG] create_kpm_subscription_style_4_all_metrics START (ORANGE C XAPP STYLE) ===\n");
  printf("[SDK-DEBUG] Input node_id: %p\n", (void*)node_id);
  
  e2_node_connected_xapp_t* node = get_e2_node_by_id(node_id);
  if (node == NULL) {
    printf("[SDK-DEBUG] ERROR: Node not found!\n");
    return NULL;
  }
  printf("[SDK-DEBUG] Found node with %zu RAN functions\n", node->len_rf);
  
  int const KPM_ran_function = 2;
  size_t const idx = find_sm_idx(node->rf, node->len_rf, eq_sm, KPM_ran_function);
  printf("[SDK-DEBUG] Found KPM RAN function at index %zu\n", idx);
  
  if (node->rf[idx].defn.kpm.ric_report_style_list == NULL) {
    printf("[SDK-DEBUG] ERROR: ric_report_style_list is NULL!\n");
    return NULL;
  }
  printf("[SDK-DEBUG] ric_report_style_list found with %zu items\n", 
         node->rf[idx].defn.kpm.sz_ric_report_style_list);
  
  // Use Report Style 4 with no filtering to get ALL available metrics
  kpm_sub_data_t* kpm_sub = (kpm_sub_data_t*)calloc(1, sizeof(kpm_sub_data_t));
  assert(kpm_sub != NULL && "Memory exhausted");
  
  *kpm_sub = gen_kpm_subs_style4(&node->rf[idx].defn.kpm, IsStat_TEST_COND_TYPE, 1000); // High threshold to include all UEs
  
  printf("[SDK-DEBUG] Final subscription details (ORANGE C XAPP STYLE):\n");
  printf("[SDK-DEBUG]   - Event trigger type: %d\n", kpm_sub->ev_trg_def.type);
  printf("[SDK-DEBUG]   - Event trigger period: %u ms\n", kpm_sub->ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms);
  printf("[SDK-DEBUG]   - Action definition count: %zu\n", kpm_sub->sz_ad);
  printf("[SDK-DEBUG]   - Action definition type: %d (FORMAT_4_ACTION_DEFINITION)\n", kpm_sub->ad[0].type);
  printf("[SDK-DEBUG]   - Matching conditions: %zu\n", kpm_sub->ad[0].frm_4.matching_cond_lst_len);
  printf("[SDK-DEBUG]   - Available metrics: %zu (ALL from RAN function!)\n", kpm_sub->ad[0].frm_4.action_def_format_1.meas_info_lst_len);
  printf("=== [SDK-DEBUG] create_kpm_subscription_style_4_all_metrics END (ORANGE C XAPP STYLE) ===\n\n");
  
  return kpm_sub;
}

// Function to create KPM subscription with Report Style 4 and NO filtering (get all UEs)
kpm_sub_data_t* create_kpm_subscription_style_4_no_filter(global_e2_node_id_t* node_id) {
  printf("\n=== [SDK-DEBUG] create_kpm_subscription_style_4_no_filter START ===\n");
  
  e2_node_connected_xapp_t* node = get_e2_node_by_id(node_id);
  if (node == NULL) {
    printf("[SDK-DEBUG] ERROR: Node not found!\n");
    return NULL;
  }
  
  int const KPM_ran_function = 2;
  size_t const idx = find_sm_idx(node->rf, node->len_rf, eq_sm, KPM_ran_function);
  
  if (node->rf[idx].defn.kpm.ric_report_style_list == NULL) {
    printf("[SDK-DEBUG] ERROR: ric_report_style_list is NULL!\n");
    return NULL;
  }
  
  // Use Report Style 4 with very permissive filtering to get all UEs
  kpm_sub_data_t* kpm_sub = (kpm_sub_data_t*)calloc(1, sizeof(kpm_sub_data_t));
  assert(kpm_sub != NULL && "Memory exhausted");
  
  *kpm_sub = gen_kpm_subs_style4(&node->rf[idx].defn.kpm, IsStat_TEST_COND_TYPE, 999999); // Very high threshold
  
  printf("[SDK-DEBUG] Created subscription with NO filtering (all UEs included)\n");
  printf("=== [SDK-DEBUG] create_kpm_subscription_style_4_no_filter END ===\n\n");
  
  return kpm_sub;
}

// Function to create KPM subscription with Report Style 4 and custom filtering
kpm_sub_data_t* create_kpm_subscription_style_4_with_filter(global_e2_node_id_t* node_id, int filter_type, int filter_value) {
  printf("\n=== [SDK-DEBUG] create_kpm_subscription_style_4_with_filter START ===\n");
  printf("[SDK-DEBUG] Filter type: %d, Filter value: %d\n", filter_type, filter_value);
  
  e2_node_connected_xapp_t* node = get_e2_node_by_id(node_id);
  if (node == NULL) {
    printf("[SDK-DEBUG] ERROR: Node not found!\n");
    return NULL;
  }
  
  int const KPM_ran_function = 2;
  size_t const idx = find_sm_idx(node->rf, node->len_rf, eq_sm, KPM_ran_function);
  
  if (node->rf[idx].defn.kpm.ric_report_style_list == NULL) {
    printf("[SDK-DEBUG] ERROR: ric_report_style_list is NULL!\n");
    return NULL;
  }
  
  // Use Report Style 4 with custom filtering
  kpm_sub_data_t* kpm_sub = (kpm_sub_data_t*)calloc(1, sizeof(kpm_sub_data_t));
  assert(kpm_sub != NULL && "Memory exhausted");
  
  *kpm_sub = gen_kpm_subs_style4(&node->rf[idx].defn.kpm, filter_type, filter_value);
  
  printf("[SDK-DEBUG] Created subscription with custom filtering\n");
  printf("=== [SDK-DEBUG] create_kpm_subscription_style_4_with_filter END ===\n\n");
  
  return kpm_sub;
}