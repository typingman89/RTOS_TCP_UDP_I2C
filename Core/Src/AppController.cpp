/*
 * AppController.cpp
 *
 *  Created on: 2026. 1. 13.
 *      Author: Tristan
 */
#include "AppController.h"
#include <stdio.h>
#include <stdarg.h> // 가변 인자 처리를 위해 필요
#include <string.h>

// main.c에 있는 핸들러 가져오기
extern I2C_HandleTypeDef hi2c1;

// --- C Interface 구현 ---
// 전역 객체 혹은 포인터로 관리 (여기서는 간단히 로컬 인스턴스 사용)

void CPP_App_Start(void) {
	// 힙이 충분하다면 new로 할당, 아니면 static 변수로 선언
	static AppController app;
	app.initAndRun();
}

// --- C++ Class 구현 ---

AppController::AppController() {
	// I2C 핸들러 연결
	this->i2cHandle = &hi2c1;

	// 1. Mutex 생성
	this->logMutex = xSemaphoreCreateMutex();
}

AppController::~AppController() {

}

void AppController::initAndRun() {
	this->log("[System] Init Task Started...\r\n");

	// 1. 초기화 대기 (PHY Link Up 등)
	osDelay(2000);

	// 2. Task 생성 (this 포인터를 인자로 넘김!)

	// (1) TCP Echo Task (LwIP Thread 사용)
	sys_thread_new("TCP_Echo", wrapperTcpEcho, this, 1024, osPriorityNormal);

	// (2) UDP Echo Task (LwIP Thread 사용)
	sys_thread_new("UDP_Echo", wrapperUdpEcho, this, 1024, osPriorityNormal);

	// (3) I2C Task (Native FreeRTOS API 사용)
	xTaskCreate((TaskFunction_t) wrapperI2cControl, "I2C_Ctrl", 512, this, osPriorityNormal, NULL);

	this->log("[System] All Tasks Launched.\r\n");

	// Init Task는 할 일을 다 했으므로 스스로 삭제하거나 모니터링 루프로 전환
//	vTaskDelete(NULL);
	for (;;) {
		this->printSystemStats();
		osDelay(5000);
	}
}

void AppController::log(const char *fmt, ...) {
	if (this->logMutex != NULL) {
		// Mutex 획득 (최대 100ms 대기)
		if (xSemaphoreTake(this->logMutex, 100) == pdTRUE) {

			va_list args;
			va_start(args, fmt);
			vprintf(fmt, args); // 표준 출력으로 전송 (_write 호출됨)
			va_end(args);

			// Mutex 반환
			xSemaphoreGive(this->logMutex);
		}
	}
}

void AppController::printSystemStats() {
	// Task 정보를 담을 충분한 버퍼 (Task 당 40바이트 정도 소요)
	char buffer[512];

	// vTaskList가 포맷팅된 문자열을 buffer에 채워줌
	// 항목: Task이름 | 상태 | 우선순위 | 남은 스택(Word단위) | Task 번호
	vTaskList(buffer);

	this->log("\r\n=================[ Task State ]=================\r\n");
	this->log("Name          State  Prio   StackLeft  Num\r\n");
	this->log("------------------------------------------------\r\n");
	this->log("%s", buffer);
	this->log("================================================\r\n");

	// 전체 Heap 메모리 잔량 확인
	size_t freeHeap = xPortGetFreeHeapSize();
	size_t minEverHeap = xPortGetMinimumEverFreeHeapSize(); // 역사상 최저 잔량

	this->log("Current Heap: %u bytes\r\n", freeHeap);
	this->log("Min Ever Heap: %u bytes\r\n", minEverHeap);
	this->log("------------------------------------------------\r\n");
}

// --- Static Wrappers (Trampoline) ---
void AppController::wrapperTcpEcho(void *arg) {
	// void* arg를 다시 AppController 클래스 포인터로 변환하여 멤버 함수 호출
	AppController *myApp = static_cast<AppController*>(arg);
	myApp->taskTcpEcho();
}

void AppController::wrapperUdpEcho(void *arg) {
	AppController *myApp = static_cast<AppController*>(arg);
	myApp->taskUdpEcho();
}

void AppController::wrapperI2cControl(void *arg) {
	AppController *myApp = static_cast<AppController*>(arg);
	myApp->taskI2cControl();
}

// --- Actual Task Logics ---

void AppController::taskTcpEcho() {
	this->log("[System] TCP Echo Tasks Launched.\r\n");
	struct netconn *conn, *newconn;
	err_t err;

	conn = netconn_new(NETCONN_TCP);
	netconn_bind(conn, IP_ADDR_ANY, 7);
	netconn_listen(conn);

	for (;;) {
		err = netconn_accept(conn, &newconn);
		printf("TCP Connect: %d\n", err);
		if (err == ERR_OK) {
			struct netbuf *buf;
			void *data;
			u16_t len;
			while (netconn_recv(newconn, &buf) == ERR_OK) {
				do {
					netbuf_data(buf, &data, &len);
					printf("Receive: %.*s\n", len, (char*) data);
					netconn_write(newconn, data, len, NETCONN_COPY); // Echo
				} while (netbuf_next(buf) >= 0);
				netbuf_delete(buf);
			}
			netconn_close(newconn);
			netconn_delete(newconn);
		}
		osDelay(10); // Yield
	}
}

void AppController::taskUdpEcho() {
	this->log("[System] UDP Echo Tasks Launched.\r\n");
	struct netconn *conn;
	struct netbuf *buf;

	conn = netconn_new(NETCONN_UDP);
	netconn_bind(conn, IP_ADDR_ANY, 7);

	for (;;) {
		if (netconn_recv(conn, &buf) == ERR_OK) {
			netconn_connect(conn, netbuf_fromaddr(buf), netbuf_fromport(buf));
			netconn_send(conn, buf); // Echo
			netconn_disconnect(conn);
			netbuf_delete(buf);
		}
	}
}

#define LCD_RS_BIT 0x01 // Register Select
#define LCD_RW_BIT 0x02 // Read/Write (거의 안씀)
#define LCD_EN_BIT 0x04 // Enable
#define LCD_BL_BIT 0x08 // Backlight (이게 1이어야 불이 켜짐)

void AppController::taskI2cControl() {
	this->log("[System] I2C Control Tasks Launched.\r\n");
	scanI2C();

	// 1. LCD 초기화 (필수)
	lcd_init();

	for(;;){
		osDelay(1000);
	}
	/*
	// 2. 화면에 "TEST" 출력
	// 첫 번째 줄로 커서 이동 (0x80)
	lcd_send_cmd(0x80);
	lcd_send_string("TEST");

	// (옵션) 두 번째 줄에 뭔가 쓰고 싶다면:
	lcd_send_cmd(0xC0); // 2번째 줄 시작 주소
	lcd_send_string("Hello");

	char lcdBuffer[32];
    uint8_t i = 0;
	for (;;) {

		sprintf(lcdBuffer, "Test %d", i);
		// 주기적으로 깜빡이거나 텍스트를 갱신하고 싶다면 여기에 작성
		// 예: 1초마다 다시 쓰기 (혹은 그냥 대기)
		lcd_send_cmd(0x80);
		lcd_send_string(lcdBuffer);

		lcd_send_cmd(0xC0); // 2번째 줄 시작 주소
		lcd_send_string(lcdBuffer);

		osDelay(1000);
		i++;

	}
	*/
}

void AppController::scanI2C() {
	this->log("[System] Scanning I2C bus...\n");

	HAL_StatusTypeDef result;
	uint8_t i;
	int foundCount = 0;

	for (i = 1; i < 128; i++) {
		/*
		 * HAL_I2C_IsDeviceReady(핸들, 주소, 시도횟수, 타임아웃)
		 * 주의: HAL 라이브러리는 주소를 왼쪽으로 1비트 시프트(<<1)해서 넣어줘야 합니다.
		 */
		result = HAL_I2C_IsDeviceReady(this->i2cHandle, (uint16_t) (i << 1), 2, 2);

		if (result == HAL_OK) {
			// 장치를 찾았을 때
			this->log("Found device at: 0x%02X (HAL Address: 0x%02X)\n", i, (i << 1));
			foundCount++;
		}
	}

	if (foundCount == 0) {
		this->log("[System] No I2C devices found.\n");
	} else {
		this->log("[System] Scan complete. Found %d device(s).\n", foundCount);
	}
}

// --- 아래는 LCD 제어 헬퍼 함수들 ---

// 상위 4비트, 하위 4비트로 나누어 전송하는 핵심 함수
void AppController::lcd_send_internal(char data, int flags) {
	uint8_t up = data & 0xF0;       // 상위 4비트
	uint8_t lo = (data << 4) & 0xF0;       // 하위 4비트

	uint8_t data_arr[4];

	// 데이터 + 플래그(BL, RS 등) + Enable Pulse 로직
	// Enable High -> Low로 떨어질 때 데이터가 LCD에 기록됨

	data_arr[0] = up | flags | LCD_BL_BIT | LCD_EN_BIT; // Enable High
	data_arr[1] = up | flags | LCD_BL_BIT;              // Enable Low
	data_arr[2] = lo | flags | LCD_BL_BIT | LCD_EN_BIT; // Enable High
	data_arr[3] = lo | flags | LCD_BL_BIT;              // Enable Low

	HAL_I2C_Master_Transmit(this->i2cHandle, LCD_ADDR, data_arr, 4, 100);
}

void AppController::lcd_send_cmd(char cmd) {
	lcd_send_internal(cmd, 0); // RS = 0 (명령어)
}

void AppController::lcd_send_data(char data) {
	lcd_send_internal(data, LCD_RS_BIT); // RS = 1 (데이터/문자)
}

void AppController::lcd_send_string(char *str) {
	while (*str) {
		lcd_send_data(*str++);
	}
}

void AppController::lcd_init() {
	// 4비트 모드 초기화 시퀀스 (매뉴얼 준수)
	osDelay(50);
	lcd_send_cmd(0x30);
	osDelay(5);
	lcd_send_cmd(0x30);
	osDelay(1);
	lcd_send_cmd(0x30);
	osDelay(10);
	lcd_send_cmd(0x20); // 4비트 모드 설정
	osDelay(10);

	// 디스플레이 설정
	lcd_send_cmd(0x28); // 4비트, 2라인, 5x8 폰트
	osDelay(1);
	lcd_send_cmd(0x08); // 화면 끔
	osDelay(1);
	lcd_send_cmd(0x01); // 화면 클리어
	osDelay(2);
	lcd_send_cmd(0x06); // 커서 우측 이동 모드
	osDelay(1);
	lcd_send_cmd(0x0C); // 화면 켬, 커서 끔
}

