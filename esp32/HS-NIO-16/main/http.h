/**
  ******************************************************************************
  * @file    http.h
  * @brief   Web server on port 80 (W5500 sockets 0 and 1).
  *
  *   GET  /               the web page (web/index.html)          login
  *   GET  /api/info       board, network, protocol states (JSON) login
  *   GET  /api/io         {"di":[..],"do":[..],"ai":[..],"aimv":[..],"ao":[..]}
  *   GET  /api/config     every setting by name (passwords left out)
  *   POST /api/config     name=value&... : checks, stores, applies
  *                        -> {"ok":true,"reboot":true|false} / {"ok":false,"err":".."}
  *   POST /api/do         n=1..4 (0 = all) & v=1|0|t
  *   POST /api/ao         n=1..4 & v=0..1000
  *   POST /api/reboot     restart
  *   POST /api/factory    factory defaults, restart
  *   GET  /cmd?s=<secret>&c=<command>   String command (cmd.h), plain-text
  *                        answer; only with "HTTP Server" on, no login
  *
  * Login: HTTP Basic authentication (the browser asks for user / password),
  * user and password from the System page.
  ******************************************************************************
  */
#ifndef __HTTP_H
#define __HTTP_H

#include "main.h"

void http_poll(void);

/* forget half-received requests (after the link went down) */
void http_reset(void);

#endif /* __HTTP_H */
