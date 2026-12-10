#include "bwc/app/app.h"
#include "bwc/browser/tabs.h"
#include "bwc/browser/search.h"
#include "bwc/browser/url.h"
#include "bwc/browser/html_text.h"
#include "bwc/bw_uri.h"
#include "bwc/bw_security.h"
#include "bwc/bw_transport.h"
#include "bwc/bw_netaddr.h"
#include "bwc/bw_discovery.h"
#include "bwc/render/sdl_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef BWC_HAVE_VULKAN
#include "bwc/render/gpu_vulkan.h"
#endif
int bwc_app_run(void){BwcTabs tabs;bwc_tabs_init(&tabs);BwcUi ui;if(!bwc_ui_init(&ui,"BWC Browser")){bwc_tabs_destroy(&tabs);return 1;}
#ifdef BWC_HAVE_VULKAN
 char gpus[2048];if(bwc_vulkan_list_gpus(gpus,sizeof(gpus)))fprintf(stderr,"Vulkan devices detected:\n%s",gpus);
#endif
 bool running=true;while(running){BwcUiAction a=bwc_ui_step(&ui,&tabs,&running);if(a.kind==BWC_UI_NONE)continue;if(a.kind==BWC_UI_NEW_TAB){bwc_tabs_add(&tabs);continue;}if(a.kind==BWC_UI_CLOSE_TAB){bwc_tabs_close_active(&tabs);continue;}if(a.kind==BWC_UI_SWITCH_TAB){if(a.tab_index<tabs.count)tabs.active=a.tab_index;continue;}if(a.kind==BWC_UI_NAVIGATE||a.kind==BWC_UI_RELOAD){BwcTab *tab=bwc_tabs_current(&tabs);if(!tab)continue;const char *input=a.kind==BWC_UI_RELOAD?tab->url:a.text;char dest[BWC_URL_MAX];bool is_search=false;if(!bwc_search_or_url(input,dest,sizeof(dest),&is_search)){bwc_ui_set_page(&ui,"Input error","Address or search query is invalid.");continue;}if(strncmp(dest,"bw://",5)!=0){bwc_ui_set_page(&ui,"Blocked","Only bw:// URIs are supported in BW Protocol mode.");continue;}BwUri bw_uri;if(!bw_uri_parse(dest,&bw_uri)){bwc_ui_set_page(&ui,"Invalid BW URI","Could not parse bw:// URI.");continue;}snprintf(tab->url,sizeof(tab->url),"%s",dest);snprintf(tab->title,sizeof(tab->title),"%s",bw_uri.host);tab->loading=true;bwc_ui_set_page(&ui,"Connecting…","Fetching over BW Protocol. Decentralized P2P content retrieval.");BwSecurityKeyPair keypair;if(!bw_security_generate_keypair(&keypair)){tab->failed=true;tab->loading=false;bwc_ui_set_page(&ui,"Connection failed","Failed to generate security keypair.");continue;}BwTransportClient *client=bw_transport_client_create();if(!client){bw_security_secure_zero(&keypair,sizeof(keypair));tab->failed=true;tab->loading=false;bwc_ui_set_page(&ui,"Connection failed","Failed to create transport client.");continue;}if(!bw_transport_client_connect(client,bw_default_host(),bw_default_port(),&keypair,NULL)){bw_transport_client_destroy(client);bw_security_secure_zero(&keypair,sizeof(keypair));tab->failed=true;tab->loading=false;bwc_ui_set_page(&ui,"Connection failed","Failed to connect to BW server.");continue;}uint32_t stream_id=bw_transport_stream_create(client->active_connection);if(stream_id==0){bw_transport_client_disconnect(client);bw_transport_client_destroy(client);bw_security_secure_zero(&keypair,sizeof(keypair));tab->failed=true;tab->loading=false;bwc_ui_set_page(&ui,"Connection failed","Failed to create stream.");continue;}const char *request_path=bw_uri.path;if(strlen(request_path)==0)request_path="/";if(!bw_transport_client_send(client,(const uint8_t*)request_path,strlen(request_path),stream_id)){bw_transport_client_disconnect(client);bw_transport_client_destroy(client);bw_security_secure_zero(&keypair,sizeof(keypair));tab->failed=true;tab->loading=false;bwc_ui_set_page(&ui,"Connection failed","Failed to send request.");continue;}uint8_t response_buffer[65536];size_t response_length=0;if(!bw_transport_client_receive(client,response_buffer,sizeof(response_buffer),&response_length,&stream_id)){bw_transport_client_disconnect(client);bw_transport_client_destroy(client);bw_security_secure_zero(&keypair,sizeof(keypair));tab->failed=true;tab->loading=false;bwc_ui_set_page(&ui,"Connection failed","Failed to receive response.");continue;}bw_transport_client_disconnect(client);bw_transport_client_destroy(client);bw_security_secure_zero(&keypair,sizeof(keypair));tab->loading=false;size_t textlen=0;char *text=bwc_html_to_text((char*)response_buffer,response_length,&textlen);if(!text){bwc_ui_set_page(&ui,"Parse error","Could not allocate page text.");continue;}free(tab->text);tab->text=text;tab->text_len=textlen;char title[160];snprintf(title,sizeof(title),"%s — BWC",bw_uri.host);bwc_ui_set_page(&ui,title,text);}}
 bwc_ui_destroy(&ui);bwc_tabs_destroy(&tabs);return 0;}
