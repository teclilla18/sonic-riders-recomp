#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int online_boot_args(int argc, char** argv);
void online_boot_wait(void); /* main thread, before devices/netplay init; renders lobby without guest frames */
int online_lobby_visible(void);
int online_boot_requested(void); /* this start is an online one (lobby shown or finished) */
void online_lobby_finish(const char* spec, const char* name, const char* peer); /* render thread */
void online_present_blank(void); /* main thread only, before the guest starts */
void online_loading_set(int loading);
int online_loading(void);
/* Mode Select keeps navigation local until a service is requested. */
enum OnlineChoice {
    ONLINE_QUICK, ONLINE_BROWSE, ONLINE_CREATE, ONLINE_PRIVATE,
    ONLINE_CODE, ONLINE_OPTIONS, ONLINE_LOCAL, ONLINE_DIRECT, ONLINE_CHOICES
};
int online_launch_choice(int choice, int seats);
int online_take_choice(void);
int platform_restart_online(void);
extern const char* g_launch_path;
#ifdef __cplusplus
}
#endif
