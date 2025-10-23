/* File : example.i */

%ignore eq_kpm_ind_data;
%ignore cp_kpm_ind_data;
%ignore free_kpm_ind_data;
%ignore eq_kpm_sub_data;
%ignore cp_kpm_sub_data;
//%ignore free_kpm_sub_data;
//%ignore free_kpm_event_trigger_def;
%ignore eq_kpm_event_trigger_def;


%module(directors="4") xapp_sdk
%include "std_string.i"
%include "std_vector.i"
%include "std_pair.i"
%include "carrays.i"
%include <typemaps.i>

%{
  /* C++'a ait olan veya C++ header'ları çağıran dosya, extern "C" bloğunun DIŞINDA olmalıdır. */
  #include "swig_wrapper.h"

/* C++ derleyicisinin C fonksiyon isimlerini bozmasını engellemek için eklendi */
#ifdef __cplusplus
extern "C" {
#endif

  /* Sadece saf C olan proje header'ları bu bloğun İÇİNDE olmalıdır */
#ifdef E2AP_V1
  #include "../../lib/e2ap/v1_01/e2ap_types/common/e2ap_global_node_id.h"
  #include "../../lib/e2ap/v1_01/e2ap_types/common/e2ap_plmn.h"
  #include "../../lib/e2ap/v1_01/e2ap_types/common/e2ap_ran_function.h"
#elif E2AP_V2
  #include "../../lib/e2ap/v2_03/e2ap_types/common/e2ap_global_node_id.h"
  #include "../../lib/e2ap/v2_03/e2ap_types/common/e2ap_plmn.h"
  #include "../../lib/e2ap/v2_03/e2ap_types/common/e2ap_ran_function.h"
#elif E2AP_V3
  #include "../../lib/e2ap/v3_01/e2ap_types/common/e2ap_global_node_id.h"
  #include "../../lib/e2ap/v3_01/e2ap_types/common/e2ap_plmn.h"
  #include "../../lib/e2ap/v3_01/e2ap_types/common/e2ap_ran_function.h"
#endif

 #include "../../util/byte_array.h"
  #include "../../sm/mac_sm/ie/mac_data_ie.h"
  #include "../../sm/rlc_sm/ie/rlc_data_ie.h"
  #include "../../sm/pdcp_sm/ie/pdcp_data_ie.h"
  #include "../../sm/slice_sm/ie/slice_data_ie.h"
  #include "../../sm/gtp_sm/ie/gtp_data_ie.h"
  #include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie.h"
  #include "../../sm/kpm_sm/kpm_sm_v03.00/kpm_sm_id.h"

  #include "../e2ap_xapp.h"

  #include "../e42_xapp_api.h"


/* extern "C" bloğunu kapatmak için eklendi */
#ifdef __cplusplus
}
#endif
%}

#ifdef SWIGPYTHON
/* uintXX_t mapping: Python -> C */
%typemap(in) uint8_t {
    $1 = (uint8_t) PyInt_AsLong($input);
}
%typemap(in) uint16_t {
    $1 = (uint16_t) PyInt_AsLong($input);
}
%typemap(in) uint32_t {
    $1 = (uint32_t) PyInt_AsLong($input);
}
%typemap(in) uint64_t {
    $1 = (uint64_t) PyInt_AsLong($input);
}

/* intXX_t mapping: Python -> C */
%typemap(in) int8_t {
    $1 = (int8_t) PyInt_AsLong($input);
}
%typemap(in) int16_t {
    $1 = (int16_t) PyInt_AsLong($input);
}
%typemap(in) int32_t {
    $1 = (int32_t) PyInt_AsLong($input);
}
%typemap(in) int64_t {
    $1 = (int64_t) PyInt_AsLong($input);
}

/* uintXX_t mapping: C -> Python */
%typemap(out) uint8_t {
    $result = PyInt_FromLong((long) $1);
}
%typemap(out) uint16_t {
    $result = PyInt_FromLong((long) $1);
}
%typemap(out) uint32_t {
    $result = PyInt_FromLong((long) $1);
}
%typemap(out) uint64_t {
    $result = PyInt_FromLong((long) $1);
}

/* intXX_t mapping: C -> Python */
%typemap(out) int8_t {
    $result = PyInt_FromLong((long) $1);
}
%typemap(out) int16_t {
    $result = PyInt_FromLong((long) $1);
}
%typemap(out) int32_t {
    $result = PyInt_FromLong((long) $1);
}
%typemap(out) int64_t {
    $result = PyInt_FromLong((long) $1);
}

#endif

%feature("director") mac_cb;
%feature("director") rlc_cb;
%feature("director") pdcp_cb;
%feature("director") slice_cb;
%feature("director") gtp_cb;
%feature("director") kpm_cb;

namespace std {
  %template(IntVector) vector<int>;
  %template(E2NodeVector) vector<E2Node>;
  %template(RANVector) vector<ran_function_t>;
  %template(MACStatsVector) vector<mac_ue_stats_impl_t>;
  %template(RLC_RBStatsVector) vector<rlc_radio_bearer_stats_t>;
  %template(PDCP_RBStatsVector) vector<pdcp_radio_bearer_stats_t>;
  %template(StringVector) vector<std::string>;
  %template(SLICE_slicesStatsVector) vector<swig_fr_slice_t>;
  %template(SLICE_UEsStatsVector) vector<ue_slice_assoc_t>;
  %template(GTP_NGUTStatsVector) vector<gtp_ngu_t_stats_t>;
  %template(StringIntPair) pair<std::string, int>;
  %template(StringDoublePair) pair<std::string, double>;
  %template(IntMetricsVector) vector<std::pair<std::string, int>>;
  %template(RealMetricsVector) vector<std::pair<std::string, double>>;
}

%array_class(kpm_act_def_t, kpm_act_def_array);

%array_class(ue_slice_assoc_t, ue_slice_assoc_array);
%array_class(fr_slice_t, slice_array);
%array_class(uint32_t, del_dl_array);
%array_class(uint32_t, del_ul_array);

%include "swig_wrapper.h"
%include "../../util/byte_array.h"

%include "../../lib/e2ap/e2ap_global_node_id_wrapper.h"
%include "../../lib/e2ap/e2ap_plmn_wrapper.h"
%include "../../lib/e2ap/e2ap_ran_function_wrapper.h"


#ifdef E2AP_V1
  %include "../../lib/e2ap/v1_01/e2ap_types/common/e2ap_global_node_id.h"
  %include "../../lib/e2ap/v1_01/e2ap_types/common/e2ap_plmn.h"
  %include "../../lib/e2ap/v1_01/e2ap_types/common/e2ap_ran_function.h"
#elif defined E2AP_V2
  %include "../../lib/e2ap/v2_03/e2ap_types/common/e2ap_global_node_id.h"
  %include "../../lib/e2ap/v2_03/e2ap_types/common/e2ap_plmn.h"
  %include "../../lib/e2ap/v2_03/e2ap_types/common/e2ap_ran_function.h"
#elif defined E2AP_V3
  %include "../../lib/e2ap/v3_01/e2ap_types/common/e2ap_global_node_id.h"
  %include "../../lib/e2ap/v3_01/e2ap_types/common/e2ap_plmn.h"
  %include "../../lib/e2ap/v3_01/e2ap_types/common/e2ap_ran_function.h"
#endif

%include "../../sm/mac_sm/ie/mac_data_ie.h"
%include "../../sm/rlc_sm/ie/rlc_data_ie.h"
%include "../../sm/pdcp_sm/ie/pdcp_data_ie.h"
%include "../../sm/slice_sm/ie/slice_data_ie.h"
%include "../../sm/gtp_sm/ie/gtp_data_ie.h"
%include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie.h"

%include "../../sm/kpm_sm/kpm_sm_v03.00/ie/kpm_data_ie/kpm_ric_info/kpm_ric_event_trigger_def.h"

%include "../e2ap_xapp.h"
%include "../e42_xapp_api.h"

// =============================================================================
// KPM NESNE YÖNETİMİ İÇİN EKLENEN BLOK
// =============================================================================

// Adım 1: Python'dan çağırılacak bir "yapıcı" (creator) fonksiyonu ekliyoruz.
// Bu, SWIG'i kpm_event_trigger_def_t için bir Python sınıfı yaratmaya zorlar.
%inline %{
  kpm_sub_data_t* new_kpm_sub_data() {
    return (kpm_sub_data_t*)calloc(1, sizeof(kpm_sub_data_t));
  }

  kpm_event_trigger_def_t* new_kpm_event_trigger_def() {
    return (kpm_event_trigger_def_t*)calloc(1, sizeof(kpm_event_trigger_def_t));
  }
  
  // İhtiyaç duyacağımız diğer yapılar için de yapıcılar ekleyebiliriz...
  // Örn: kpm_act_def_t* new_kpm_action_definition() { ... }
  void add_kpm_action_def_format4(kpm_sub_data_t* sub);
  void set_kpm_threshold_operator(kpm_sub_data_t* sub, int operator_type);
  void set_kpm_threshold_value(kpm_sub_data_t* sub, int threshold_val);
  void add_kpm_test_condition(kpm_sub_data_t* sub, int test_condition, int threshold_value);
  void add_kpm_action_def_cell_level_format4(kpm_sub_data_t* sub, const char* meas_name);
  kpm_sub_data_t* create_kpm_subscription_from_node_capabilities(global_e2_node_id_t* id);
  
  // Format 3 specific functions (per-UE measurements)
  void add_kpm_action_def_format3(kpm_sub_data_t* sub);
  void add_kpm_action_def_ue_level_format3(kpm_sub_data_t* sub, const char* meas_name);
  
  // Report Style 4 functions for comprehensive metric collection (like Orange C xApp)
  kpm_sub_data_t* create_kpm_subscription_style_4_all_metrics(global_e2_node_id_t* node_id);
  kpm_sub_data_t* create_kpm_subscription_style_4_no_filter(global_e2_node_id_t* node_id);
  kpm_sub_data_t* create_kpm_subscription_style_4_with_filter(global_e2_node_id_t* node_id, int filter_type, int filter_value);
%}

// Adım 2: SWIG'e Python nesneleri silindiğinde C belleğini nasıl temizleyeceğini öğretiyoruz.
// Python'un çöp toplayıcısı (Garbage Collector) çalıştığında bu fonksiyonlar çağrılacak.
/*
%extend kpm_event_trigger_def_t {
    ~kpm_event_trigger_def_t() {
        // Bu yıkıcı, new_kpm_event_trigger_def ile oluşturulan nesneyi temizler.
        // C'deki free_ fonksiyonunu çağırıyoruz.
        free_kpm_event_trigger_def($self);
    }
}

%extend kpm_sub_data_t {
    ~kpm_sub_data_t() {
        // Bu yıkıcı da ana abonelik nesnesini temizler.
        free_kpm_sub_data($self);
    }
}
*/


%extend E2Node {
    // Bu C++ fonksiyonu, ran_func vektörünün tamamını döndürür.
    // SWIG, '%template(RANVector) ...' tanımı sayesinde bu C++ vektörünü
    // otomatik olarak ve doğru bir şekilde tam teşekküllü bir Python listesine çevirecektir.
    std::vector<ran_function_t> get_ran_functions() {
        return $self->ran_func;
    }
}

