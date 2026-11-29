/* without runtime/{mbedtls,nghttp2}/<os> (tools/build_net_libs.py) this PC cannot host online play */
#include "rt.h"
void online_server_start(void){
  if(online_is_host())
    LOG("online: this build cannot host (no TLS/HTTP2 libraries)\n");
}
