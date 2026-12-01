/**
  ******************************************************************************
  * @file    webpage.h
  * @brief   The single-page web interface (web/index.html), served at /.
  *          Embedded by the build (EMBED_TXTFILES in main/CMakeLists.txt):
  *          edit web/index.html and build again.
  ******************************************************************************
  */
#ifndef __WEBPAGE_H
#define __WEBPAGE_H

#include <stdint.h>

extern const char web_index_start[] asm("_binary_index_html_start");
extern const char web_index_end[]   asm("_binary_index_html_end");

#define web_index       web_index_start
#define web_index_len   ((uint32_t)(web_index_end - web_index_start - 1))   /* EMBED_TXTFILES adds a 0 */

#endif /* __WEBPAGE_H */
