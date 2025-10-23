# ODINE xApp v2 - Enhanced KPM Metrics Collection

## Overview

This enhanced version of the ODINE xApp extracts cell and UE specific information from E2SM-KPM messages to provide the same granular data as the .txt files exported by the ns-3 simulation.

## Key Features

### ✅ Cell Context Extraction
- Extracts cell ID from KPM headers and metric names
- Tracks cell-specific measurements
- Correlates metrics with cell context

### ✅ UE Context Tracking  
- Extracts UE IDs from Format 3 messages
- Supports multiple UE ID types (gNB, DU, CU-UP)
- Tracks per-UE measurements

### ✅ Structured Data Storage
- Stores metrics in database with full context
- Links measurements to specific cells and UEs
- Enables real-time analysis

### ✅ CSV Export
- Exports data in same format as simulation .txt files
- Periodic export during runtime
- Final export on exit

### ✅ Metric Classification
- Automatically categorizes metrics (DU/CU-UP/CU-CP)
- Based on metric name patterns
- Enables RAN function analysis

## Data Structure

Each metric record contains:
```c
typedef struct {
    uint64_t timestamp;      // Measurement timestamp
    uint16_t cell_id;        // Cell identifier
    uint64_t ue_id;          // UE identifier (0 for cell-level)
    char ue_id_type[32];     // Type of UE ID
    char metric_name[256];   // Metric name
    double metric_value;     // Metric value
    char metric_type[32];    // RAN function type (DU/CU-UP/CU-CP)
} metric_record_t;
```

## Output Format

### Console Output
```
=== KPM FORMAT 3 - UE-LEVEL MEASUREMENTS #1 ===
Timestamp: 2024-01-20 10:30:45.123456
Cell Context: Cell ID = 2
UE Measurement Report List Length: 1

--- UE Report 0 ---
  UE ID: gNB_UE_ID = 6
  Measurement Data List Length: 1
  Measurement Info List Length: 15
    TB.TotNbrDl.1.UEID = 255
    RRU.PrbUsedDl.UEID = 15.290000
    DRB.PdcpSduVolumeDl_Filter.UEID = 72004.000000
```

### CSV Export
```csv
timestamp,cell_id,ue_id,ue_id_type,metric_name,metric_value,metric_type
1758282242373,2,0,CELL_LEVEL,TB.TotNbrDl.1.UEID,255.000000,DU
1758282242373,2,6,gNB_UE_ID,RRU.PrbUsedDl.UEID,15.290000,DU
1758282242373,2,6,gNB_UE_ID,DRB.PdcpSduVolumeDl_Filter.UEID,72004.000000,CU-UP
```

## Comparison with Simulation .txt Files

| Aspect | Simulation .txt | xApp Export |
|--------|-----------------|-------------|
| **Format** | CSV with headers | CSV with headers |
| **Cell Context** | Filename + column | cell_id column |
| **UE Context** | ueImsiComplete column | ue_id + ue_id_type columns |
| **Metric Names** | Full names | Full names |
| **Values** | Raw values | Raw values |
| **Timestamps** | Simulation time | Real-time |

## Build and Run

### Compile
```bash
cd /home/cankurtulan/oran_native/flexric/examples/xApp/c/odine
make -f Makefile_odine2
```

### Run
```bash
./xapp_odine2
```

### Run with Simulation
1. Start ns-3 simulation with `enableE2FileLogging=false`
2. Start RIC
3. Run xApp: `./xapp_odine2`
4. Metrics will be exported to `xapp_metrics_export.csv`

## Configuration

### Reporting Period
```c
static uint64_t period_ms = 100;  // 100ms reporting period
```

### Export Frequency
- Every 100 measurements during runtime
- Final export on exit (Ctrl+C)

### Supported Metrics

#### DU Metrics
- `TB.TotNbrDl.1.UEID` - Total Downlink Transport Blocks
- `TB.TotNbrDlInitial.UEID` - Initial Transmission TBs
- `TB.TotNbrDlInitial.Qpsk.UEID` - QPSK Initial TBs
- `TB.TotNbrDlInitial.16Qam.UEID` - 16QAM Initial TBs
- `TB.TotNbrDlInitial.64Qam.UEID` - 64QAM Initial TBs
- `TB.ErrTotalNbrDl.1.UEID` - Error Transport Blocks
- `RRU.PrbUsedDl.UEID` - PRB Usage Downlink
- `CARR.PDSCHMCSDist.Bin*.UEID` - MCS Distribution Bins
- `L1M.RS-SINR.Bin*.UEID` - SINR Distribution Bins
- `DRB.BufferSize.Qos.UEID` - RLC Buffer Occupancy
- `DRB.UEThpDl.UEID` - UE Throughput Downlink

#### CU-UP Metrics
- `DRB.PdcpSduVolumeDl_Filter.UEID` - PDCP SDU Volume Downlink
- `DRB.PdcpPduNbrDl.Qos.UEID` - PDCP PDU Number Downlink
- `DRB.PdcpSduDelayDl.UEID` - PDCP SDU Delay Downlink
- `DRB.PdcpSduBitRateDl.UEID` - PDCP SDU Bit Rate Downlink
- `Tot.PdcpSduNbrDl.UEID` - Total PDCP SDU Number Downlink
- `QosFlow.PdcpPduVolumeDL_Filter.UEID` - QoS Flow PDCP PDU Volume

#### CU-CP Metrics
- `DRB.EstabSucc.5QI.UEID` - DRB Establishment Success
- `DRB.RelActNbr.5QI.UEID` - DRB Release Active Number
- `L3servingSINR3gpp_cell_*` - Serving Cell SINR
- `L3neighSINRListOf_UEID_*` - Neighbor Cell SINR

## Troubleshooting

### No Cell Context
- Check if metric names contain `_cell_` pattern
- Verify KPM header extraction
- Enable debug output

### No UE Context
- Ensure Format 3 messages are being received
- Check UE ID extraction logic
- Verify subscription to Format 3

### Memory Issues
- Monitor metric database size
- Adjust export frequency
- Check for memory leaks

## Files

- `xapp_odine2.c` - Enhanced xApp source code
- `Makefile_odine2` - Build configuration
- `compare_xapps.py` - Comparison script
- `README_odine2.md` - This documentation

## Dependencies

- FlexRIC xApp SDK
- KPM Service Model
- RC Service Model
- pthread library
- Standard C library

## License

Licensed under the OAI Public License, Version 1.1
