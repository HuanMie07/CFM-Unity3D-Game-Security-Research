#pragma once

// 待对接：Paradise 厂商驱动库与协议头已从工程移除。
// 这里只保留项目内部仍需要的纯数据类型（寄存器枚举、观察点配置与记录布局），
// 不包含任何厂商实现或函数声明。接入真实驱动时，请在此对齐厂商 ABI。

#include <cstdint>

#define PARADISE_BP_OP_NONE 0x0
#define PARADISE_BP_OP_READ 0x1
#define PARADISE_BP_OP_WRITE 0x2
#define PARADISE_HWBP_MAX_POINTS 16
#define PARADISE_HWBP_MAX_RECORDS 256

enum paradise_hwbp_type {
    PARADISE_HWBP_EMPTY = 0,
    PARADISE_HWBP_READ = 1,
    PARADISE_HWBP_WRITE = 2,
    PARADISE_HWBP_READ_WRITE = 3,
    PARADISE_HWBP_EXECUTE = 4,
};

enum paradise_hwbp_scope {
    PARADISE_HWBP_MAIN_THREAD = 0,
    PARADISE_HWBP_OTHER_THREADS = 1,
    PARADISE_HWBP_ALL_THREADS = 2,
};

enum paradise_hwbp_register {
    PARADISE_REG_PC = 0,
    PARADISE_REG_HIT_COUNT,
    PARADISE_REG_LR,
    PARADISE_REG_SP,
    PARADISE_REG_ORIG_X0,
    PARADISE_REG_SYSCALLNO,
    PARADISE_REG_PSTATE,
    PARADISE_REG_X0,
    PARADISE_REG_X1,
    PARADISE_REG_X2,
    PARADISE_REG_X3,
    PARADISE_REG_X4,
    PARADISE_REG_X5,
    PARADISE_REG_X6,
    PARADISE_REG_X7,
    PARADISE_REG_X8,
    PARADISE_REG_X9,
    PARADISE_REG_X10,
    PARADISE_REG_X11,
    PARADISE_REG_X12,
    PARADISE_REG_X13,
    PARADISE_REG_X14,
    PARADISE_REG_X15,
    PARADISE_REG_X16,
    PARADISE_REG_X17,
    PARADISE_REG_X18,
    PARADISE_REG_X19,
    PARADISE_REG_X20,
    PARADISE_REG_X21,
    PARADISE_REG_X22,
    PARADISE_REG_X23,
    PARADISE_REG_X24,
    PARADISE_REG_X25,
    PARADISE_REG_X26,
    PARADISE_REG_X27,
    PARADISE_REG_X28,
    PARADISE_REG_X29,
    PARADISE_REG_FPSR,
    PARADISE_REG_FPCR,
    PARADISE_REG_Q0,
    PARADISE_REG_Q1,
    PARADISE_REG_Q2,
    PARADISE_REG_Q3,
    PARADISE_REG_Q4,
    PARADISE_REG_Q5,
    PARADISE_REG_Q6,
    PARADISE_REG_Q7,
    PARADISE_REG_Q8,
    PARADISE_REG_Q9,
    PARADISE_REG_Q10,
    PARADISE_REG_Q11,
    PARADISE_REG_Q12,
    PARADISE_REG_Q13,
    PARADISE_REG_Q14,
    PARADISE_REG_Q15,
    PARADISE_REG_Q16,
    PARADISE_REG_Q17,
    PARADISE_REG_Q18,
    PARADISE_REG_Q19,
    PARADISE_REG_Q20,
    PARADISE_REG_Q21,
    PARADISE_REG_Q22,
    PARADISE_REG_Q23,
    PARADISE_REG_Q24,
    PARADISE_REG_Q25,
    PARADISE_REG_Q26,
    PARADISE_REG_Q27,
    PARADISE_REG_Q28,
    PARADISE_REG_Q29,
    PARADISE_REG_Q30,
    PARADISE_REG_Q31,
    PARADISE_REG_COUNT,
};

#define PARADISE_BP_SET_MASK(record, reg, op)                     \
    do {                                                          \
        int byte_index = (reg) >> 2;                              \
        int bit_offset = ((reg) & 0x3) << 1;                      \
        (record)->mask[byte_index] &= ~(0x3 << bit_offset);       \
        (record)->mask[byte_index] |= ((op) & 0x3) << bit_offset; \
    } while (0)

#define PARADISE_BP_GET_MASK(record, reg) \
    (((record)->mask[(reg) >> 2] >> (((reg) & 0x3) << 1)) & 0x3)

struct paradise_hwbp_record {
    uint8_t mask[18];
    uint64_t hit_count;
    uint64_t pc;
    uint64_t lr;
    uint64_t sp;
    uint64_t orig_x0;
    uint64_t syscallno;
    uint64_t pstate;
    uint64_t x0, x1, x2, x3, x4, x5, x6, x7, x8, x9;
    uint64_t x10, x11, x12, x13, x14, x15, x16, x17, x18, x19;
    uint64_t x20, x21, x22, x23, x24, x25, x26, x27, x28, x29;
    uint32_t fpsr;
    uint32_t fpcr;
    __uint128_t q0, q1, q2, q3, q4, q5, q6, q7, q8, q9;
    __uint128_t q10, q11, q12, q13, q14, q15, q16, q17, q18, q19;
    __uint128_t q20, q21, q22, q23, q24, q25, q26, q27, q28, q29;
    __uint128_t q30, q31;
};

struct paradise_hwbp_point_config {
    uint64_t address;
    uint32_t type;
    uint32_t length;
    uint32_t scope;
    uint32_t reserved;
};

struct paradise_hwbp_config {
    int32_t tgid;
    uint32_t point_count;
    uint64_t num_brps;
    uint64_t num_wrps;
    paradise_hwbp_point_config points[PARADISE_HWBP_MAX_POINTS];
};

static_assert(sizeof(paradise_hwbp_record) == 848,
              "paradise_hwbp_record ABI mismatch");
static_assert(sizeof(paradise_hwbp_config) == 408,
              "paradise_hwbp_config ABI mismatch");
