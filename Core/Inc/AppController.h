/*
 * AppController.h
 *
 *  Created on: 2026. 1. 13.
 *      Author: Tristan
 */

#ifndef INC_APPCONTROLLER_H_
#define INC_APPCONTROLLER_H_

#ifdef __cplusplus
/* C++ 영역: 클래스 정의 */

#include "main.h"
#include "cmsis_os.h"
#include "lwip/api.h"
#include "lwip/sys.h"
#include "semphr.h"

class AppController {
public:
	AppController();  // 생성자
	virtual ~AppController();

	// 초기화 및 Task 실행 (Main Entry Point)
	void initAndRun();

	// 스레드 안전한 로그 출력 함수 (가변 인자 사용)
	void log(const char *fmt, ...);

	// 현재 시스템 상태 출력 (Debug용)
	void printSystemStats();
private:
	// --- 실제 동작할 멤버 함수들 (Logic) ---
	void taskTcpEcho();
	void taskUdpEcho();
	void taskI2cControl();

	// --- FreeRTOS와 연결할 Static Wrapper 함수들 (Trampoline) ---
	// FreeRTOS는 C함수 포인터만 받으므로, static 함수로 받아서 객체(this)로 연결해줍니다.
	static void wrapperTcpEcho(void *arg);
	static void wrapperUdpEcho(void *arg);
	static void wrapperI2cControl(void *arg);

	// 필요한 변수들
	I2C_HandleTypeDef *i2cHandle;

	// 로그 출력을 보호할 Mutex
	SemaphoreHandle_t logMutex;

private:
	// QAPASS 제어요
	// LCD 제어용 상수 및 함수
	const uint8_t LCD_ADDR = (0x27 << 1); // 0x27이 안되면 (0x3F << 1) 로 변경

	void scanI2C();

	void lcd_send_cmd(char cmd);
	void lcd_send_data(char data);
	void lcd_send_string(char *str);
	void lcd_init();
	void lcd_send_internal(char data, int flags); // 실제 I2C 전송 담당
};
#endif // __cplusplus

/* C 영역: main.c에서 호출할 함수 원형 */
#ifdef __cplusplus
extern "C" {
#endif

// main.c의 defaultTask에서 이 함수를 부릅니다.
void CPP_App_Start(void);

#ifdef __cplusplus
}
#endif

#endif /* INC_APPCONTROLLER_H_ */
