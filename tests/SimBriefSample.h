#pragma once

#include <QByteArray>

// The shape of SimBrief's answer with json=1: figures as text, empty fields as {}. The flight is invented.
inline QByteArray simBriefSample() {
    return R"({"fetch":{"userid":"1","status":"Success","time":"0.01"},
"params":{"units":"kgs","time_generated":"1797757200"},
"general":{"icao_airline":"TST","flight_number":"42","initial_altitude":"36000","route":"OKRIX UM975 NATLI","route_distance":"583","avg_wind_comp":"-12"},
"origin":{"icao_code":"LFMN","iata_code":"NCE","pos_lat":"43.665278","pos_long":"7.215","elevation":"12","name":"NICE","plan_rwy":"04L"},
"destination":{"icao_code":"EGLF","iata_code":"FAB","pos_lat":"51.275833","pos_long":"-0.776389","elevation":"238","name":"FARNBOROUGH","plan_rwy":"24"},
"alternate":{"icao_code":"EGHH","pos_lat":"50.78","pos_long":"-1.8425","elevation":"38","name":"BOURNEMOUTH","plan_rwy":"26"},
"navlog":{"fix":[
{"ident":"NIZ","name":"NIZ","type":"vor","pos_lat":"43.77","pos_long":"7.25","via_airway":"NIZ5A","is_sid_star":"1","altitude_feet":"6000"},
{"ident":"TOC","name":"TOP OF CLIMB","type":"ltlg","pos_lat":"44.2","pos_long":"6.6","via_airway":"DCT","is_sid_star":"0","altitude_feet":"36000"},
{"ident":"OKRIX","name":"OKRIX","type":"wpt","pos_lat":"45.5","pos_long":"5.2","via_airway":"DCT","is_sid_star":"0","altitude_feet":"36000"},
{"ident":"NATLI","name":"NATLI","type":"wpt","pos_lat":"48.9","pos_long":"2.1","via_airway":"UM975","is_sid_star":"0","altitude_feet":"36000"},
{"ident":"GWC","name":"GOODWOOD","type":"vor","pos_lat":"50.85","pos_long":"-0.75","via_airway":"GWC1F","is_sid_star":"1","altitude_feet":"9000"},
{"ident":"EGLF","name":"FARNBOROUGH","type":"apt","pos_lat":"51.275833","pos_long":"-0.776389","via_airway":"GWC1F","is_sid_star":"1","altitude_feet":"238"}]},
"fuel":{"taxi":"50","enroute_burn":"500","plan_ramp":"1000"},
"weights":{"est_zfw":"3000","est_tow":{},"pax_count":"2"},
"times":{"sched_out":"1797757200","est_time_enroute":"5640"},
"aircraft":{"icaocode":"C25A","reg":"FTEST"}})";
}
