#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <pthread.h>

#include "ladder.h"
#include <string.h>

// =================================================================
// [1] CẤU HÌNH AES (MODIFIED)
// =================================================================
#define CBC 1
#define ECB 0
#define CTR 0

// Include file source AES (Đảm bảo aes.c nằm cùng thư mục)
#include "aes.c"

// Tăng kích thước bộ đệm để chứa dữ liệu Padding
#undef MAX_MB_FRAME
#define MAX_MB_FRAME 512

// KEY 128 bits (16 Bytes)
uint8_t KEY_AES[] = { 0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 
                      0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c };
// IV 128 bits (16 Bytes)
uint8_t IV_AES[]  = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 
                      0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f };

// Hàm tính Padding
int calc_padding(int len){
    if(len % 16 == 0) return len;
    return ((len / 16) + 1) * 16;
}
// =================================================================

#define MAX_DISCRETE_INPUT              8192
#define MAX_COILS                       8192
#define MAX_HOLD_REGS                   8192
#define MAX_INP_REGS                    1024

#define MIN_16B_RANGE                   1024
#define MAX_16B_RANGE                   2047
#define MIN_32B_RANGE                   2048
#define MAX_32B_RANGE                   4095
#define MIN_64B_RANGE                   4096
#define MAX_64B_RANGE                   8191

#define MB_FC_NONE                      0
#define MB_FC_READ_COILS                1
#define MB_FC_READ_INPUTS               2
#define MB_FC_READ_HOLDING_REGISTERS    3
#define MB_FC_READ_INPUT_REGISTERS      4
#define MB_FC_WRITE_COIL                5
#define MB_FC_WRITE_REGISTER            6
#define MB_FC_WRITE_MULTIPLE_COILS      15
#define MB_FC_WRITE_MULTIPLE_REGISTERS  16
#define MB_FC_DEBUG_INFO                0x41
#define MB_FC_DEBUG_SET                 0x42
#define MB_FC_DEBUG_GET                 0x43
#define MB_FC_DEBUG_GET_LIST            0x44
#define MB_FC_DEBUG_GET_MD5             0x45
#define MB_FC_ERROR                     255

#define ERR_NONE                        0
#define ERR_ILLEGAL_FUNCTION            1
#define ERR_ILLEGAL_DATA_ADDRESS        2
#define ERR_ILLEGAL_DATA_VALUE          3
#define ERR_SLAVE_DEVICE_FAILURE        4
#define ERR_SLAVE_DEVICE_BUSY           6


#define bitRead(value, bit) (((value) >> (bit)) & 0x01)
#define bitSet(value, bit) ((value) |= (1UL << (bit)))
#define bitClear(value, bit) ((value) &= ~(1UL << (bit)))
#define bitWrite(value, bit, bitvalue) (bitvalue ? bitSet(value, bit) : bitClear(value, bit))

#define lowByte(w) ((unsigned char) ((w) & 0xff))
#define highByte(w) ((unsigned char) ((w) >> 8))

IEC_BOOL mb_discrete_input[MAX_DISCRETE_INPUT];
IEC_BOOL mb_coils[MAX_COILS];
IEC_UINT mb_input_regs[MAX_INP_REGS];
IEC_UINT mb_holding_regs[MAX_HOLD_REGS];

int MessageLength;

#include "debug.h"

extern char md5[];
extern unsigned long __tick;

#define MB_DEBUG_SUCCESS                 0x7E
#define MB_DEBUG_ERROR_OUT_OF_BOUNDS     0x81
#define MB_DEBUG_ERROR_OUT_OF_MEMORY     0x82
#define SAME_ENDIANNESS                  0
#define REVERSE_ENDIANNESS               1

int word(unsigned char byte1, unsigned char byte2)
{
    int returnValue;
    returnValue = (int)(byte1 << 8) | (int)byte2;
    return returnValue;
}

void mapUnusedIO()
{
    pthread_mutex_lock(&bufferLock);

    for(int i = 0; i < MAX_DISCRETE_INPUT; i++)
    {
        if (bool_input[i/8][i%8] == NULL) bool_input[i/8][i%8] = &mb_discrete_input[i];
    }

    for(int i = 0; i < MAX_COILS; i++)
    {
        if (bool_output[i/8][i%8] == NULL) bool_output[i/8][i%8] = &mb_coils[i];
    }

    for (int i = 0; i < MAX_INP_REGS; i++)
    {
        if (int_input[i] == NULL) int_input[i] = &mb_input_regs[i];
    }

    for (int i = 0; i <= MAX_16B_RANGE; i++)
    {
        if (i < MIN_16B_RANGE)  
        {
            if (int_output[i] == NULL) int_output[i] = &mb_holding_regs[i];
        }
        else if (i >= MIN_16B_RANGE && i <= MAX_16B_RANGE)
        {
            if (int_memory[i - MIN_16B_RANGE] == NULL) int_memory[i - MIN_16B_RANGE] = &mb_holding_regs[i];
        }
    }

    pthread_mutex_unlock(&bufferLock);
}

void ModbusError(unsigned char *buffer, int mb_error)
{
    buffer[4] = 0;
    buffer[5] = 3;
    buffer[7] = buffer[7] | 0x80; //set the highest bit
    buffer[8] = mb_error;
    MessageLength = 9;
}

void ReadCoils(unsigned char *buffer, int bufferSize)
{
    int Start, ByteDataLength, CoilDataLength;
    int mb_error = ERR_NONE;

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8], buffer[9]);
    CoilDataLength = word(buffer[10], buffer[11]);
    ByteDataLength = CoilDataLength / 8; 
    if(ByteDataLength * 8 < CoilDataLength) ByteDataLength++;

    if (ByteDataLength > 255) { ModbusError(buffer, ERR_ILLEGAL_DATA_ADDRESS); return; }

    buffer[4] = highByte(ByteDataLength + 3);
    buffer[5] = lowByte(ByteDataLength + 3); 
    buffer[8] = ByteDataLength;     

    pthread_mutex_lock(&bufferLock);
    for(int i = 0; i < ByteDataLength ; i++)
    {
        for(int j = 0; j < 8; j++)
        {
            int position = Start + i * 8 + j;
            if (position < MAX_COILS)
            {
                if (bool_output[position/8][position%8] != NULL)
                    bitWrite(buffer[9 + i], j, *bool_output[position/8][position%8]);
                else
                    bitWrite(buffer[9 + i], j, 0);
            }
            else mb_error = ERR_ILLEGAL_DATA_ADDRESS;
        }
    }
    pthread_mutex_unlock(&bufferLock);

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else MessageLength = ByteDataLength + 9;
}

void ReadDiscreteInputs(unsigned char *buffer, int bufferSize)
{
    int Start, ByteDataLength, InputDataLength;
    int mb_error = ERR_NONE;

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8],buffer[9]);
    InputDataLength = word(buffer[10],buffer[11]);
    ByteDataLength = InputDataLength / 8;
    if(ByteDataLength * 8 < InputDataLength) ByteDataLength++;

    if (ByteDataLength > 255) { ModbusError(buffer, ERR_ILLEGAL_DATA_ADDRESS); return; }

    buffer[4] = highByte(ByteDataLength + 3);
    buffer[5] = lowByte(ByteDataLength + 3); 
    buffer[8] = ByteDataLength;     

    pthread_mutex_lock(&bufferLock);
    for(int i = 0; i < ByteDataLength ; i++)
    {
        for(int j = 0; j < 8; j++)
        {
            int position = Start + i * 8 + j;
            if (position < MAX_DISCRETE_INPUT)
            {
                if (bool_input[position/8][position%8] != NULL)
                    bitWrite(buffer[9 + i], j, *bool_input[position/8][position%8]);
                else
                    bitWrite(buffer[9 + i], j, 0);
            }
            else mb_error = ERR_ILLEGAL_DATA_ADDRESS;
        }
    }
    pthread_mutex_unlock(&bufferLock);

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else MessageLength = ByteDataLength + 9;
}

//-----------------------------------------------------------------------------
// [MODIFIED] Implementation of Modbus/TCP Read Holding Registers
// Đã tích hợp mã hóa AES cho Response nếu UnitID = 99
//-----------------------------------------------------------------------------
void ReadHoldingRegisters(unsigned char *buffer, int bufferSize)
{
    int Start, WordDataLength, ByteDataLength;
    int mb_error = ERR_NONE;

    // Kiểm tra Unit ID (99 = Secure)
    int unit_id = buffer[6];
    int is_secure = (unit_id == 99);

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8],buffer[9]);
    WordDataLength = word(buffer[10],buffer[11]);
    ByteDataLength = WordDataLength * 2;

    if (ByteDataLength > 255) { ModbusError(buffer, ERR_ILLEGAL_DATA_ADDRESS); return; }

    // Chuẩn bị Header (Chưa có data)
    buffer[4] = highByte(ByteDataLength + 3);
    buffer[5] = lowByte(ByteDataLength + 3); 
    buffer[8] = ByteDataLength;     

    // Buffer tạm để chứa Dữ liệu thô (Plaintext)
    uint8_t temp_data[512];
    memset(temp_data, 0, 512);

    // LẤY DỮ LIỆU TỪ BỘ NHỚ (Vào temp_data thay vì buffer trực tiếp)
    pthread_mutex_lock(&bufferLock);
    for(int i = 0; i < WordDataLength; i++)
    {
        int position = Start + i;
        if (position < MIN_16B_RANGE)  
        {
            if (int_output[position] != NULL) {
                temp_data[i * 2] = highByte(*int_output[position]);
                temp_data[i * 2 + 1] = lowByte(*int_output[position]);
            }
        }
        else if (position >= MIN_16B_RANGE && position <= MAX_16B_RANGE)
        {
            if (int_memory[position - MIN_16B_RANGE] != NULL) {
                temp_data[i * 2] = highByte(*int_memory[position - MIN_16B_RANGE]);
                temp_data[i * 2 + 1] = lowByte(*int_memory[position - MIN_16B_RANGE]);
            }
        }
        else if (position >= MIN_32B_RANGE && position <= MAX_32B_RANGE)
        {
            if (dint_memory[(position - MIN_32B_RANGE)/2] != NULL) {
                if ((position - MIN_32B_RANGE) % 2 == 0) { //first word
                    uint16_t tempValue = (uint16_t)(*dint_memory[(position - MIN_32B_RANGE)/2] >> 16);
                    temp_data[i * 2] = highByte(tempValue);
                    temp_data[i * 2 + 1] = lowByte(tempValue);
                } else { //second word
                    uint16_t tempValue = (uint16_t)(*dint_memory[(position - MIN_32B_RANGE)/2] & 0xffff);
                    temp_data[i * 2] = highByte(tempValue);
                    temp_data[i * 2 + 1] = lowByte(tempValue);
                }
            } else {
                temp_data[i * 2] = highByte(mb_holding_regs[position]);
                temp_data[i * 2 + 1] = lowByte(mb_holding_regs[position]);
            }
        }
        // (Bỏ qua phần 64-bit để code gọn, nếu cần thì thêm vào tương tự)
        else {
             // Mặc định lấy từ mảng holding regs nếu không map
             temp_data[i * 2] = highByte(mb_holding_regs[position]);
             temp_data[i * 2 + 1] = lowByte(mb_holding_regs[position]);
        }
    }
    pthread_mutex_unlock(&bufferLock);

    // --- MÃ HÓA DỮ LIỆU NẾU LÀ KÊNH MẬT ---
    if (is_secure) 
    {
        // Chỉ mã hóa nếu đủ block 16 byte (Kepserver phải đọc [8] short)
        if (ByteDataLength % 16 == 0) 
        {
            struct AES_ctx ctx;
            AES_init_ctx_iv(&ctx, KEY_AES, IV_AES);
            AES_CBC_encrypt_buffer(&ctx, temp_data, ByteDataLength);
        }
    }

    // COPY DỮ LIỆU (Đã mã hóa hoặc chưa) VÀO BUFFER CHÍNH
    for (int k = 0; k < ByteDataLength; k++) {
        buffer[9 + k] = temp_data[k];
    }

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else MessageLength = ByteDataLength + 9;
}

void ReadInputRegisters(unsigned char *buffer, int bufferSize)
{
    int Start, WordDataLength, ByteDataLength;
    int mb_error = ERR_NONE;

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8],buffer[9]);
    WordDataLength = word(buffer[10],buffer[11]);
    ByteDataLength = WordDataLength * 2;

    if (ByteDataLength > 255) { ModbusError(buffer, ERR_ILLEGAL_DATA_ADDRESS); return; }

    buffer[4] = highByte(ByteDataLength + 3);
    buffer[5] = lowByte(ByteDataLength + 3); 
    buffer[8] = ByteDataLength;     

    pthread_mutex_lock(&bufferLock);
    for(int i = 0; i < WordDataLength; i++)
    {
        int position = Start + i;
        if (position < MAX_INP_REGS)
        {
            if (int_input[position] != NULL) {
                buffer[ 9 + i * 2] = highByte(*int_input[position]);
                buffer[10 + i * 2] = lowByte(*int_input[position]);
            } else {
                buffer[ 9 + i * 2] = 0;
                buffer[10 + i * 2] = 0;
            }
        }
        else mb_error = ERR_ILLEGAL_DATA_ADDRESS;
    }
    pthread_mutex_unlock(&bufferLock);

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else MessageLength = ByteDataLength + 9;
}

void WriteCoil(unsigned char *buffer, int bufferSize)
{
    int Start;
    int mb_error = ERR_NONE;

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8], buffer[9]);

    if (Start < MAX_COILS)
    {
        unsigned char value;
        if (word(buffer[10], buffer[11]) > 0) value = 1;
        else value = 0;

        pthread_mutex_lock(&bufferLock);
        if (bool_output[Start/8][Start%8] != NULL) *bool_output[Start/8][Start%8] = value;
        pthread_mutex_unlock(&bufferLock);
    }
    else mb_error = ERR_ILLEGAL_DATA_ADDRESS;

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else {
        buffer[4] = 0;
        buffer[5] = 6; 
        MessageLength = 12;
    }
}

int writeToRegisterWithoutLocking(int position, uint16_t value)
{
    if (position < MIN_16B_RANGE) {
        if (int_output[position] != NULL) *int_output[position] = value;
    }
    else if (position >= MIN_16B_RANGE && position <= MAX_16B_RANGE) {
        if (int_memory[position - MIN_16B_RANGE] != NULL) *int_memory[position - MIN_16B_RANGE] = value;
    }
    else if (position >= MIN_32B_RANGE && position <= MAX_32B_RANGE) {
        if (dint_memory[(position - MIN_32B_RANGE) / 2] == NULL) mb_holding_regs[position] = value;
        else {
            int bit_offset = (1 - ((position - MIN_32B_RANGE) % 2)) * 16;
            *dint_memory[(position - MIN_32B_RANGE) / 2] &= ~(((uint32_t) 0xffff) << bit_offset);
            *dint_memory[(position - MIN_32B_RANGE) / 2] |= ((uint32_t) value) << bit_offset;
        }
    }
    else if (position >= MIN_64B_RANGE && position <= MAX_64B_RANGE) {
        // Simplified for brevity
        mb_holding_regs[position] = value; 
    }
    else return ERR_ILLEGAL_DATA_ADDRESS;
    return ERR_NONE;
}

void WriteRegister(unsigned char *buffer, int bufferSize)
{
    int Start;
    int mb_error = ERR_NONE;

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8],buffer[9]);

    pthread_mutex_lock(&bufferLock);
    mb_error = writeToRegisterWithoutLocking(Start, word(buffer[10], buffer[11]));
    pthread_mutex_unlock(&bufferLock);

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else {
        buffer[4] = 0;
        buffer[5] = 6; 
        MessageLength = 12;
    }
}

void WriteMultipleCoils(unsigned char *buffer, int bufferSize)
{
    int Start, ByteDataLength, CoilDataLength;
    int mb_error = ERR_NONE;

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8],buffer[9]);
    CoilDataLength = word(buffer[10],buffer[11]);
    ByteDataLength = CoilDataLength / 8;
    if(ByteDataLength * 8 < CoilDataLength) ByteDataLength++;

    if ( (bufferSize < (13 + ByteDataLength)) || (buffer[12] != ByteDataLength) ) {
        ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return;
    }

    buffer[4] = 0;
    buffer[5] = 6; 

    pthread_mutex_lock(&bufferLock);
    for(int i = 0; i < ByteDataLength ; i++)
    {
        for(int j = 0; j < 8; j++)
        {
            int position = Start + i * 8 + j;
            if (position < MAX_COILS) {
                if (bool_output[position/8][position%8] != NULL) *bool_output[position/8][position%8] = bitRead(buffer[13 + i], j);
            } else mb_error = ERR_ILLEGAL_DATA_ADDRESS;
        }
    }
    pthread_mutex_unlock(&bufferLock);

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else MessageLength = 12;
}

//-----------------------------------------------------------------------------
// [MODIFIED] Implementation of Modbus/TCP Write Multiple Registers
// Đã tích hợp giải mã AES cho Request nếu UnitID = 99
//-----------------------------------------------------------------------------
void WriteMultipleRegisters(unsigned char *buffer, int bufferSize)
{
    int Start, WordDataLength, ByteDataLength;
    int mb_error = ERR_NONE;

    // Kiểm tra Unit ID
    int unit_id = buffer[6];
    int is_secure = (unit_id == 99);

    if (bufferSize < 12) { ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return; }

    Start = word(buffer[8],buffer[9]);
    WordDataLength = word(buffer[10],buffer[11]);
    ByteDataLength = WordDataLength * 2;

    if ( (bufferSize < (13 + ByteDataLength)) || (buffer[12] != ByteDataLength) ) {
        ModbusError(buffer, ERR_ILLEGAL_DATA_VALUE); return;
    }

    // 1. TÁCH DỮ LIỆU (Data bắt đầu từ byte 13)
    uint8_t *data_ptr = &buffer[13];

    // 2. GIẢI MÃ (NẾU LÀ KÊNH MẬT)
    if (is_secure)
    {
        if (ByteDataLength % 16 == 0) 
        {
            struct AES_ctx ctx;
            AES_init_ctx_iv(&ctx, KEY_AES, IV_AES);
            // Giải mã trực tiếp tại vùng nhớ buffer
            AES_CBC_decrypt_buffer(&ctx, data_ptr, ByteDataLength);
        }
    }

    // 3. GHI DỮ LIỆU (ĐÃ GIẢI MÃ) VÀO BỘ NHỚ
    buffer[4] = 0;
    buffer[5] = 6; 

    pthread_mutex_lock(&bufferLock);
    for(int i = 0; i < WordDataLength; i++)
    {
        int position = Start + i;
        uint16_t val = word(data_ptr[i * 2], data_ptr[i * 2 + 1]);
        
        int error = writeToRegisterWithoutLocking(position, val);
        if (error != ERR_NONE) mb_error = error;
    }
    pthread_mutex_unlock(&bufferLock);

    if (mb_error != ERR_NONE) ModbusError(buffer, mb_error);
    else MessageLength = 12;
}

void debugInfo(unsigned char *mb_frame)
{
    uint16_t variableCount = get_var_count();
    MessageLength = 10;
    mb_frame[7] = MB_FC_DEBUG_INFO;
    mb_frame[8] = (uint8_t)(variableCount >> 8); 
    mb_frame[9] = (uint8_t)(variableCount & 0xFF); 
}

void debugSetTrace(unsigned char *mb_frame, uint16_t varidx, uint8_t flag, uint16_t len, void *value)
{
    uint16_t variableCount = get_var_count();
    if (varidx >= variableCount || len > (MAX_MB_FRAME - 7)) {
        MessageLength = 9;
        mb_frame[7] = MB_FC_DEBUG_SET;
        mb_frame[8] = MB_DEBUG_ERROR_OUT_OF_BOUNDS;
        return;
    }
    set_trace((size_t)varidx, (bool)flag, value);
    MessageLength = 9;
    mb_frame[7] = MB_FC_DEBUG_SET;
    mb_frame[8] = MB_DEBUG_SUCCESS;
}

void debugGetTrace(unsigned char *mb_frame, uint16_t startidx, uint16_t endidx)
{
    uint16_t variableCount = get_var_count();
    if (startidx >= variableCount || endidx >= variableCount || startidx > endidx) {
        MessageLength = 9;
        mb_frame[7] = MB_FC_DEBUG_GET;
        mb_frame[8] = MB_DEBUG_ERROR_OUT_OF_BOUNDS;
        return;
    }

    uint16_t lastVarIdx = startidx;
    size_t responseSize = 0;
    uint8_t *responsePtr = &(mb_frame[17]); 
    
    for (uint16_t varidx = startidx; varidx <= endidx; varidx++) 
    {
        size_t varSize = get_var_size(varidx);
        if ((responseSize + 17) + varSize <= MAX_MB_FRAME) {
            void *varAddr = get_var_addr(varidx);
            memcpy(responsePtr, varAddr, varSize);
            responsePtr += varSize;
            responseSize += varSize;
            lastVarIdx = varidx;
        } else break;
    }

    MessageLength = 13 + responseSize; 
    mb_frame[7] = MB_FC_DEBUG_GET;
    mb_frame[8] = MB_DEBUG_SUCCESS;
    mb_frame[9] = (uint8_t)(lastVarIdx >> 8); 
    mb_frame[10] = (uint8_t)(lastVarIdx & 0xFF); 
    mb_frame[11] = (uint8_t)((__tick >> 24) & 0xFF); 
    mb_frame[12] = (uint8_t)((__tick >> 16) & 0xFF); 
    mb_frame[13] = (uint8_t)((__tick >> 8) & 0xFF);  
    mb_frame[14] = (uint8_t)(__tick & 0xFF);         
    mb_frame[15] = (uint8_t)(responseSize >> 8); 
    mb_frame[16] = (uint8_t)(responseSize & 0xFF); 
}

void debugGetTraceList(unsigned char *mb_frame, uint16_t numIndexes, uint8_t *indexArray)
{
    uint16_t response_idx = 17;  
    uint16_t responseSize = 0;
    uint16_t lastVarIdx = 0;
    uint16_t variableCount = get_var_count();

    #ifdef MBSERIAL
        #define VARIDX_SIZE 20
    #else
        #define VARIDX_SIZE 60
    #endif

    uint16_t varidx_array[VARIDX_SIZE];

    if (numIndexes > VARIDX_SIZE) {
        MessageLength = 9;
        mb_frame[7] = MB_FC_DEBUG_GET_LIST;
        mb_frame[8] = MB_DEBUG_ERROR_OUT_OF_MEMORY;
        return;
    }

    for (uint16_t i = 0; i < numIndexes; i++) {
        varidx_array[i] = (uint16_t)indexArray[i * 2] << 8 | indexArray[i * 2 + 1];
    }

    for (uint16_t i = 0; i < numIndexes; i++) {
        if (varidx_array[i] >= variableCount) {
            MessageLength = 3;
            mb_frame[7] = MB_FC_DEBUG_GET_LIST;
            mb_frame[8] = MB_DEBUG_ERROR_OUT_OF_BOUNDS;
            return;
        }
        size_t varSize = get_var_size(varidx_array[i]);
        if (response_idx + varSize <= MAX_MB_FRAME) {
            void *varAddr = get_var_addr(varidx_array[i]);
            memcpy(&mb_frame[response_idx], varAddr, varSize);
            response_idx += varSize;
            responseSize += varSize;
            lastVarIdx = varidx_array[i];
        } else break;
    }

    MessageLength = response_idx;
    mb_frame[7] = MB_FC_DEBUG_GET_LIST;
    mb_frame[8] = MB_DEBUG_SUCCESS;
    mb_frame[9] = (uint8_t)(lastVarIdx >> 8); 
    mb_frame[10] = (uint8_t)(lastVarIdx & 0xFF); 
    mb_frame[11] = (uint8_t)((__tick >> 24) & 0xFF); 
    mb_frame[12] = (uint8_t)((__tick >> 16) & 0xFF); 
    mb_frame[13] = (uint8_t)((__tick >> 8) & 0xFF);  
    mb_frame[14] = (uint8_t)(__tick & 0xFF);         
    mb_frame[15] = (uint8_t)(responseSize >> 8); 
    mb_frame[16] = (uint8_t)(responseSize & 0xFF); 
}

void debugGetMd5(unsigned char *mb_frame, void *endianness)
{
    uint16_t endian_check = 0;
    memcpy(&endian_check, endianness, 2);
    if (endian_check == 0xDEAD) set_endianness(SAME_ENDIANNESS);
    else if (endian_check == 0xADDE) set_endianness(REVERSE_ENDIANNESS);
    else {
        MessageLength = 9;
        mb_frame[7] = MB_FC_DEBUG_GET_MD5;
        mb_frame[8] = MB_DEBUG_ERROR_OUT_OF_BOUNDS;
    }

    mb_frame[7] = MB_FC_DEBUG_GET_MD5;
    mb_frame[8] = MB_DEBUG_SUCCESS;

    int md5_len = 0;
    for (md5_len = 0; md5[md5_len] != '\0'; md5_len++) {
        mb_frame[md5_len + 9] = md5[md5_len];
    }
    MessageLength = md5_len + 9;
}

int readModbusMessage(int fd, unsigned char *buffer, size_t bufferSize)
{
    int messageSize = 0;
#define MODBUS_HEADER_SIZE 6
    if (bufferSize < MODBUS_HEADER_SIZE) return -1;
    do {
        int bytesRead = read(fd, buffer + messageSize, MODBUS_HEADER_SIZE - messageSize);
        if (bytesRead <= 0) return bytesRead;
        messageSize += bytesRead;
    } while (messageSize < MODBUS_HEADER_SIZE);

    uint16_t length = ((uint16_t)buffer[4] << 8) | buffer[5];
    size_t totalMessageSize = MODBUS_HEADER_SIZE + length;
    if (totalMessageSize > bufferSize) return -1;

    while (messageSize < totalMessageSize) {
        int bytesRead = read(fd, buffer + messageSize, totalMessageSize - messageSize);
        if (bytesRead <= 0) return bytesRead;
        messageSize += bytesRead;
    }
    return messageSize;
}

//-----------------------------------------------------------------------------
// [MODIFIED] Hàm xử lý chính: Chỉ điều hướng, KHÔNG CAN THIỆP MÃ HÓA Ở ĐÂY
// Mã hóa đã được thực hiện trong ReadHoldingRegisters / WriteMultipleRegisters
//-----------------------------------------------------------------------------
int processModbusMessage(unsigned char *buffer, int bufferSize)
{
    MessageLength = 0;
    uint16_t field1 = (uint16_t)buffer[8] << 8 | (uint16_t)buffer[9];
    uint16_t field2 = (uint16_t)buffer[10] << 8 | (uint16_t)buffer[11];
    uint8_t flag = buffer[10];
    uint16_t len = (uint16_t)buffer[11] << 8 | (uint16_t)buffer[12];
    void *value = &buffer[13];
    void *endianness_check = &buffer[8];

    if (bufferSize < 8) { ModbusError(buffer, ERR_ILLEGAL_FUNCTION); }
    else if(buffer[7] == MB_FC_READ_COILS) { ReadCoils(buffer, bufferSize); }
    else if(buffer[7] == MB_FC_READ_INPUTS) { ReadDiscreteInputs(buffer, bufferSize); }
    else if(buffer[7] == MB_FC_READ_HOLDING_REGISTERS) { ReadHoldingRegisters(buffer, bufferSize); } // Đã có AES
    else if(buffer[7] == MB_FC_READ_INPUT_REGISTERS) { ReadInputRegisters(buffer, bufferSize); }
    else if(buffer[7] == MB_FC_WRITE_COIL) { WriteCoil(buffer, bufferSize); }
    else if(buffer[7] == MB_FC_WRITE_REGISTER) { WriteRegister(buffer, bufferSize); }
    else if(buffer[7] == MB_FC_WRITE_MULTIPLE_COILS) { WriteMultipleCoils(buffer, bufferSize); }
    else if(buffer[7] == MB_FC_WRITE_MULTIPLE_REGISTERS) { WriteMultipleRegisters(buffer, bufferSize); } // Đã có AES
    else if(buffer[7] == MB_FC_DEBUG_INFO) { debugInfo(buffer); }
    else if(buffer[7] == MB_FC_DEBUG_GET) { debugGetTrace(buffer, field1, field2); }
    else if(buffer[7] == MB_FC_DEBUG_GET_LIST) { debugGetTraceList(buffer, field1, &buffer[10]); }
    else if(buffer[7] == MB_FC_DEBUG_SET) { debugSetTrace(buffer, field1, flag, len, value); }
    else if(buffer[7] == MB_FC_DEBUG_GET_MD5) { debugGetMd5(buffer, endianness_check); }
    else { ModbusError(buffer, ERR_ILLEGAL_FUNCTION); }

    return MessageLength;
}