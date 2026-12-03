#pragma once
#include <stdint.h>

struct OwrxServer {
    const char *id,*name,*city,*countryCode,*country,*host;
    uint16_t port;
    bool secure;
};
// Verified against the rx-tx.info Serbian OpenWebRX entries. YT3IN/YT3NI
// deliberately excluded from this initial catalogue at the owner's request.
inline constexpr OwrxServer OWRX_SERVERS[]={
    {"kilohertz","kilohertz","Novi Sad","RS","Serbia","sdr.kilohertz021.org",443,true},
    {"yu7or","YU7OR / YT7ZT","Kula","RS","Serbia","webrx.ddns.net",80,false},
    {"yt1gs","YT1GS","Nis","RS","Serbia","sdr.voxgalactica.com",443,true},
    {"yt2dt","YT2DT","Krusevac","RS","Serbia","yu1ado.duckdns.org",443,false},
    {"kosutnjak","SDR Kosutnjak","Belgrade","RS","Serbia","sdrkosutnjak.321.rs",8073,false}
};
inline constexpr unsigned OWRX_SERVER_COUNT=sizeof(OWRX_SERVERS)/sizeof(OWRX_SERVERS[0]);
