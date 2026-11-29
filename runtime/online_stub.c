/* without runtime/{mbedtls,nghttp2}/<os> (tools/build_net_libs.py) this PC cannot host online play */
#include "rt.h"
void online_server_start(void){
  static int said; if(!said && online_is_host() && ++said)
    LOG("online: this build cannot host (no TLS/HTTP2 libraries)\n");
}
void online_certs_ensure(void){ LOG("online: this build cannot make the certificates (no TLS library): copy ca.der from a full build into <game>_online/\n"); }
