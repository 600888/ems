#pragma once
#include <common/database/wiring.h>

#include <string_view>

#include "web/transport/json.h"

namespace ems::web {
struct WiringCheck {
    Json issues = Json::array();
    bool valid = true;
    std::size_t bindings = 0;

    /** @brief 记录带图内定位的问题。
     * @param[in] reason 原因码。
     * @param[in] path 正文内的 JSON Pointer。
     * @param[in] id 图元或导线 ID。
     * @param[in] warning 是否仅警告。
     */
    void issue(const std::string& reason, const std::string& path, const std::string& id = {},
               bool warning = false);
};

/** @brief 解析接线图请求并拒绝重复键及过深的嵌套。
 * @param[in] body UTF-8 请求正文。
 * @return 解析结果，失败抛 ApiError 或 Json 异常。
 */
Json parse_wiring(std::string_view body);

/** @brief 检查规范小写图纸标识。
 * @param[in] id 候选标识。
 * @return 是否符合 UUID 格式。
 */
bool drawing_id_valid(const std::string& id);

/** @brief 规范化图名和数字并检查结构及图内引用。
 * @param[in,out] doc 可修改的正文。
 * @return 校验结果，未知字段抛 ApiError。
 */
WiringCheck check_document(Json& doc);

/** @brief 读取存储正文并核对摘要列。
 * @param[in] row 仓储行。
 * @param[out] check 结构诊断。
 * @return 规范化正文，损坏时抛 ApiError。
 */
Json read_document(const database::WiringRow& row, WiringCheck& check);
}  // namespace ems::web
