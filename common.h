#pragma once

#define CONSTEVAL_HEADER "consteval_header.h"

#define MAX_TEMP 1100
#define MAX_PWM ((unsigned int)(CONFIG_MAX_PWM))
#define MAX_AUTO 1

#define FORMAT_STATUS_FMT "temp:%d/%d, pwm:%u/%u/%u, auto:%d\n"

#if CONFIG_AUTO == CONFIG_AUTO_NONE
  #define FORMAT_STATUS_AUTO_NONE "temp:%d, pwm:%u/%u\n"
#endif

#define STR(X) STR_HELPER(X)
#define STR_HELPER(X) #X

#define BUF_SIZE 64

#define MAX_PWM_STATUS_FMT "max_pwm = %u\r\n"
