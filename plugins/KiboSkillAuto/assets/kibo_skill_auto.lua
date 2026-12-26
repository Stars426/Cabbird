-- KiboSkillAuto 核心 Lua 模块 (安装到 _G.KiboSkillAuto)
-- 全部游戏接口基于实机探针确认
-- 支持通过 Cabbird 插件热重载或放置 state/plugins/mayuzumi.kibo-skill-auto/override.lua 覆盖

local M = {}

local ACTIVE_SKILL_COND_ID = 13081
local COMMAND_PET_ULTRA_SLOT = 5
local DEFAULT_TARGET_COUNT = 50
local MAX_LOGS = 80
local MAX_PREVIEW_BATCHES = 60

local ABYSS_TARGET_MODE_INT = 1      -- AbyssModeNewer
local ABYSS_TARGET_LEVEL_ID = 10001  -- 塑流圜影Ⅰ
local ABYSS_TARGET_DUNGEON_ID = 34760
local ABYSS_TRIGGER_CFG_ID = 4012

-- Generated from ddlwu/AzurPromiliaData CN tables (egg_poolitem, egg_pooltype, pet_rank) on 2026-12-24.
local EGG_POOL = {
    [1001] = {[500046]=1, [500047]=1, [500048]=5, [500051]=5, [500054]=1, [500056]=1, [500058]=1, [500070]=1, [500313]=10, [500323]=1},
    [1002] = {[500046]=1, [500047]=1, [500048]=5, [500051]=5, [500054]=1, [500056]=1, [500058]=1, [500070]=1, [500313]=10, [500323]=1},
    [1003] = {[500046]=1, [500047]=1, [500048]=5, [500051]=5, [500054]=1, [500056]=1, [500058]=1, [500070]=1, [500313]=10, [500323]=1},
    [1004] = {[500046]=1, [500047]=1, [500048]=5, [500051]=5, [500054]=1, [500056]=1, [500058]=1, [500070]=1, [500313]=10, [500323]=1},
    [1005] = {[500046]=1, [500047]=1, [500048]=5, [500051]=5, [500054]=1, [500056]=1, [500058]=1, [500070]=1, [500313]=10, [500323]=1},
    [20004001] = {[500023]=10000},
    [20004002] = {[500156]=10000},
    [20004003] = {[500095]=10000},
    [20004004] = {[500114]=10000},
    [20004005] = {[500126]=10000},
    [20004006] = {[500147]=10000},
    [20004007] = {[500213]=10000},
    [20004008] = {[500123]=10000},
    [20004009] = {[500093]=10000},
    [20004010] = {[500005]=10000},
    [20004011] = {[500173]=10000},
    [20004012] = {[500164]=10000},
    [20004013] = {[500046]=10000},
    [20004014] = {[500002]=10000},
    [20004015] = {[500133]=10000},
    [20004016] = {[500120]=10000},
    [20004017] = {[500035]=10000},
    [20004018] = {[500132]=10000},
    [20004019] = {[500206]=10000},
    [20101001] = {[500002]=356, [500005]=356, [500023]=445, [500035]=395, [500046]=395, [500092]=475, [500093]=445, [500095]=445, [500114]=356, [500120]=395, [500123]=395, [500126]=356, [500132]=356, [500133]=445, [500147]=356, [500156]=475, [500164]=395, [500173]=356, [500206]=475, [500213]=356, [500365]=712, [500602]=712, [500819]=548, [500896]=356},
    [20101002] = {[500002]=356, [500005]=356, [500023]=445, [500035]=395, [500046]=395, [500092]=475, [500093]=445, [500095]=445, [500114]=356, [500120]=395, [500123]=395, [500126]=356, [500132]=356, [500133]=445, [500147]=356, [500156]=475, [500164]=395, [500173]=356, [500206]=475, [500213]=356, [500365]=712, [500602]=712, [500819]=548, [500896]=356},
    [20201001] = {[500023]=384, [500092]=410, [500120]=341, [500206]=410, [500213]=307, [500365]=614, [500371]=614, [500602]=614, [500817]=473},
    [20201002] = {[500023]=384, [500092]=410, [500120]=341, [500206]=410, [500213]=307, [500365]=614, [500371]=614, [500602]=614, [500817]=473},
    [30004001] = {[500043]=10000},
    [30004002] = {[500051]=10000},
    [30004003] = {[500138]=10000},
    [30004004] = {[500020]=10000},
    [30004005] = {[500064]=10000},
    [30004006] = {[500037]=10000},
    [30004007] = {[500083]=10000},
    [30004008] = {[500058]=10000},
    [30004009] = {[500097]=10000},
    [30004010] = {[500066]=10000},
    [30004011] = {[500186]=10000},
    [30004012] = {[500040]=10000},
    [30004013] = {[500129]=10000},
    [30004014] = {[500057]=10000},
    [30004015] = {[500179]=10000},
    [30004016] = {[500354]=10000},
    [30004017] = {[500261]=10000},
    [30004018] = {[500244]=10000},
    [30004019] = {[500258]=10000},
    [30101001] = {[500020]=408, [500023]=383, [500037]=408, [500040]=408, [500043]=408, [500051]=408, [500057]=408, [500058]=408, [500064]=408, [500066]=408, [500083]=408, [500092]=408, [500093]=383, [500095]=383, [500133]=383, [500135]=471, [500138]=408, [500156]=408, [500167]=408, [500186]=408, [500206]=408, [500207]=612, [500211]=408, [500244]=408, [500258]=408, [500261]=408, [500319]=408, [500354]=408, [500365]=612, [500368]=383, [500573]=612, [500602]=612, [500819]=471, [500896]=408, [500932]=408},
    [30101002] = {[500020]=408, [500023]=383, [500037]=408, [500040]=408, [500043]=408, [500051]=408, [500057]=408, [500058]=408, [500064]=408, [500066]=408, [500083]=408, [500092]=408, [500093]=383, [500095]=383, [500133]=383, [500135]=471, [500138]=408, [500156]=408, [500167]=408, [500186]=408, [500206]=408, [500207]=612, [500211]=408, [500244]=408, [500258]=408, [500261]=408, [500319]=408, [500354]=408, [500365]=612, [500368]=383, [500573]=612, [500602]=612, [500819]=471, [500896]=408, [500932]=408},
    [30101003] = {[500020]=408, [500023]=383, [500037]=408, [500040]=408, [500043]=408, [500051]=408, [500057]=408, [500058]=408, [500064]=408, [500066]=408, [500083]=408, [500092]=408, [500093]=383, [500095]=383, [500133]=383, [500135]=471, [500138]=408, [500156]=408, [500167]=408, [500186]=408, [500206]=408, [500207]=612, [500211]=408, [500244]=408, [500258]=408, [500261]=408, [500319]=408, [500354]=408, [500365]=612, [500368]=383, [500573]=612, [500602]=612, [500819]=471, [500896]=408, [500932]=408},
    [30101004] = {[500020]=408, [500023]=383, [500037]=408, [500040]=408, [500043]=408, [500051]=408, [500057]=408, [500058]=408, [500064]=408, [500066]=408, [500083]=408, [500092]=408, [500093]=383, [500095]=383, [500133]=383, [500135]=471, [500138]=408, [500156]=408, [500167]=408, [500186]=408, [500206]=408, [500207]=612, [500211]=408, [500244]=408, [500258]=408, [500261]=408, [500319]=408, [500354]=408, [500365]=612, [500368]=383, [500573]=612, [500602]=612, [500819]=471, [500896]=408, [500932]=408},
    [30102001] = {[500005]=968, [500037]=1290, [500058]=1290, [500083]=1290, [500138]=1290, [500156]=1290, [500211]=1290, [500244]=1290, [500319]=968},
    [30102002] = {[500002]=2000, [500066]=2667, [500186]=2667, [500261]=2667},
    [30102003] = {[500020]=5714, [500114]=4286},
    [30102004] = {[500043]=1273, [500064]=1273, [500092]=1273, [500120]=1061, [500123]=1061, [500126]=955, [500368]=1194, [500573]=1910},
    [30102005] = {[500023]=1601, [500035]=1423, [500046]=1423, [500147]=1281, [500207]=2562, [500258]=1708, [500896]=1281},
    [30102006] = {[500040]=1275, [500051]=1275, [500057]=1275, [500083]=1275, [500132]=956, [500133]=1196, [500135]=1471, [500138]=1275},
    [30102007] = {[500057]=2139, [500164]=1783, [500167]=2000, [500173]=1604, [500368]=2005, [500819]=2468},
    [30102008] = {[500043]=2254, [500093]=2113, [500206]=2254, [500365]=3380, [500932]=2254},
    [30102009] = {[500095]=1648, [500213]=1319, [500319]=2637, [500354]=1758, [500573]=2637, [500602]=2637},
    [30201001] = {[500097]=329, [500117]=438, [500129]=329, [500167]=408, [500179]=351, [500214]=526, [500247]=526, [500254]=438, [500293]=526, [500319]=408, [500357]=329, [500371]=526, [500399]=329, [500419]=438, [500467]=351, [500469]=329, [500516]=526, [500557]=438, [500576]=526, [500599]=438, [500602]=526, [500605]=526, [500713]=526, [500812]=404, [500815]=329, [500817]=404},
    [30201002] = {[500097]=329, [500117]=438, [500129]=329, [500167]=408, [500179]=351, [500214]=526, [500247]=526, [500254]=438, [500293]=526, [500319]=408, [500357]=329, [500371]=526, [500399]=329, [500419]=438, [500467]=351, [500469]=329, [500516]=526, [500557]=438, [500576]=526, [500599]=438, [500602]=526, [500605]=526, [500713]=526, [500812]=404, [500815]=329, [500817]=404},
    [30201003] = {[500097]=329, [500117]=438, [500129]=329, [500167]=408, [500179]=351, [500214]=526, [500247]=526, [500254]=438, [500293]=526, [500319]=408, [500357]=329, [500371]=526, [500399]=329, [500419]=438, [500467]=351, [500469]=329, [500516]=526, [500557]=438, [500576]=526, [500599]=438, [500602]=526, [500605]=526, [500713]=526, [500812]=404, [500815]=329, [500817]=404},
    [30201004] = {[500097]=329, [500117]=438, [500129]=329, [500167]=408, [500179]=351, [500214]=526, [500247]=526, [500254]=438, [500293]=526, [500319]=408, [500357]=329, [500371]=526, [500399]=329, [500419]=438, [500467]=351, [500469]=329, [500516]=526, [500557]=438, [500576]=526, [500599]=438, [500602]=526, [500605]=526, [500713]=526, [500812]=404, [500815]=329, [500817]=404},
    [30202001] = {[500214]=2826, [500293]=2826, [500319]=2174, [500812]=2174, [500817]=2174},
    [30202002] = {[500097]=2778, [500293]=4444, [500399]=2778},
    [30202003] = {[500254]=4545, [500713]=5455},
    [30202004] = {[500092]=1733, [500120]=1444, [500357]=1625, [500371]=2599, [500605]=2599},
    [30202005] = {[500023]=2027, [500357]=2027, [500419]=2703, [500516]=3243},
    [30202006] = {[500419]=1312, [500467]=1049, [500469]=984, [500576]=1574, [500599]=1312, [500713]=1574, [500812]=1211, [500815]=984},
    [30202007] = {[500129]=2381, [500167]=2380, [500247]=3810, [500576]=3810},
    [30202008] = {[500117]=3333, [500206]=2667, [500365]=4000},
    [30202009] = {[500179]=1839, [500213]=1379, [500319]=1724, [500557]=2299, [500602]=2759, [500815]=1724},
    [40003001] = {[500037]=985, [500058]=985, [500083]=985, [500138]=985, [500211]=985, [500214]=1477, [500244]=985, [500293]=1477, [500319]=1136, [500609]=10000, [500812]=1136},
    [40003002] = {[500037]=985, [500058]=985, [500083]=985, [500138]=985, [500211]=985, [500214]=1477, [500244]=985, [500293]=1477, [500319]=1136, [500764]=10000, [500812]=1136},
    [40003003] = {[500066]=1569, [500097]=1471, [500110]=10000, [500186]=1569, [500261]=1569, [500293]=2353, [500399]=1471},
    [40003004] = {[500020]=2667, [500079]=10000, [500254]=3333, [500713]=4000},
    [40003005] = {[500043]=1270, [500054]=10000, [500064]=1270, [500304]=1270, [500357]=1190, [500368]=1190, [500573]=1905, [500605]=1905},
    [40003006] = {[500057]=1404, [500069]=10000, [500129]=1316, [500167]=1754, [500247]=2105, [500368]=1316, [500576]=2105},
    [40003007] = {[500037]=985, [500058]=985, [500083]=985, [500138]=985, [500211]=985, [500214]=1477, [500244]=985, [500293]=1477, [500319]=1136, [500609]=10000, [500812]=1136},
    [40003008] = {[500037]=985, [500058]=985, [500083]=985, [500138]=985, [500211]=985, [500214]=1477, [500244]=985, [500293]=1477, [500319]=1136, [500764]=10000, [500812]=1136},
    [40003009] = {[500066]=1569, [500097]=1471, [500110]=10000, [500186]=1569, [500261]=1569, [500293]=2353, [500399]=1471},
    [40003010] = {[500020]=2667, [500079]=10000, [500254]=3333, [500713]=4000},
    [40003011] = {[500043]=1270, [500054]=10000, [500064]=1270, [500304]=1270, [500357]=1190, [500368]=1190, [500573]=1905, [500605]=1905},
    [40003012] = {[500057]=1404, [500069]=10000, [500129]=1316, [500167]=1754, [500247]=2105, [500368]=1316, [500576]=2105},
    [40004001] = {[500304]=10000},
    [50000201] = {[500054]=1, [500069]=1, [500079]=1, [500110]=1, [500220]=1, [500313]=1, [500364]=1, [500537]=1, [500609]=1, [500764]=1, [500871]=1},
    [50001001] = {[500871]=10000},
    [50001002] = {[500537]=10000},
    [50001003] = {[500364]=10000},
    [50001004] = {[500220]=10000},
    [50001005] = {[500313]=10000},
    [50001006] = {[500609]=10000},
    [50001007] = {[500764]=10000},
    [50001008] = {[500110]=10000},
    [50001009] = {[500079]=10000},
    [50001010] = {[500054]=10000},
    [50001011] = {[500069]=10000},
    [50001201] = {[500054]=1, [500069]=1, [500079]=1, [500110]=1, [500609]=1, [500764]=1},
    [50003001] = {[500043]=1000, [500167]=1000, [500244]=1000, [500254]=1000, [500258]=1000, [500261]=1000, [500304]=1000, [500319]=1000, [500399]=1000, [500573]=1000, [500871]=10000},
}
local PET_RANK = {
    [500002] = { 500003, 20 },
    [500003] = { 500004, 40 },
    [500005] = { 500006, 20 },
    [500006] = { 500007, 40 },
    [500020] = { 500021, 30 },
    [500021] = { 500022, 60 },
    [500023] = { 500024, 40 },
    [500025] = { 500231, 60, "3#499001#1" },
    [500037] = { 500038, 30 },
    [500038] = { 500039, 60 },
    [500040] = { 500041, 40 },
    [500041] = { 500042, 60, "3#499003#1" },
    [500043] = { 500044, 30 },
    [500044] = { 500045, 45 },
    [500045] = { 500185, 60, "3#499002#1" },
    [500046] = { 500047, 30 },
    [500047] = { 500048, 60 },
    [500051] = { 500052, 40 },
    [500052] = { 500053, 60, "3#499007#1" },
    [500054] = { 500055, 40 },
    [500055] = { 500056, 60 },
    [500057] = { 500025, 40 },
    [500064] = { 500353, 30 },
    [500066] = { 500067, 30 },
    [500067] = { 500068, 60 },
    [500069] = { 500070, 60 },
    [500079] = { 500080, 40 },
    [500080] = { 500081, 60 },
    [500083] = { 500084, 30 },
    [500084] = { 500085, 60, "3#499005#1" },
    [500092] = { 500001, 20 },
    [500095] = { 500096, 40, "3#499004#1" },
    [500097] = { 500098, 60 },
    [500110] = { 500111, 50 },
    [500111] = { 500026, 70 },
    [500114] = { 500115, 20 },
    [500115] = { 500116, 40 },
    [500117] = { 500118, 60 },
    [500123] = { 500124, 30 },
    [500124] = { 500125, 60 },
    [500126] = { 500127, 20 },
    [500127] = { 500128, 40 },
    [500129] = { 500130, 40 },
    [500130] = { 500131, 60 },
    [500133] = { 500134, 20 },
    [500135] = { 500137, 60 },
    [500138] = { 500139, 25 },
    [500139] = { 500140, 40, "3#499006#1" },
    [500147] = { 500148, 20 },
    [500148] = { 500149, 40 },
    [500156] = { 500157, 20 },
    [500157] = { 500158, 40 },
    [500164] = { 500165, 20 },
    [500165] = { 500166, 40 },
    [500167] = { 500168, 40 },
    [500173] = { 500174, 20 },
    [500174] = { 500175, 40 },
    [500179] = { 500180, 40 },
    [500180] = { 500181, 60 },
    [500186] = { 500187, 60 },
    [500207] = { 500208, 40 },
    [500208] = { 500209, 60 },
    [500211] = { 500212, 60 },
    [500214] = { 500215, 40 },
    [500215] = { 500216, 60 },
    [500244] = { 500245, 40 },
    [500245] = { 500246, 60 },
    [500247] = { 500248, 40 },
    [500248] = { 500249, 60 },
    [500254] = { 500255, 40 },
    [500255] = { 500256, 60 },
    [500258] = { 500259, 40 },
    [500259] = { 500260, 60 },
    [500261] = { 500262, 40 },
    [500262] = { 500263, 60 },
    [500293] = { 500294, 40 },
    [500294] = { 500295, 60 },
    [500297] = { 500298, 30 },
    [500304] = { 500305, 40 },
    [500305] = { 500306, 60 },
    [500319] = { 500320, 40 },
    [500320] = { 500321, 60 },
    [500353] = { 500065, 60 },
    [500354] = { 500355, 30 },
    [500357] = { 500358, 60 },
    [500365] = { 500366, 30 },
    [500366] = { 500367, 60 },
    [500368] = { 500369, 40 },
    [500369] = { 500370, 60 },
    [500419] = { 500420, 40 },
    [500420] = { 500421, 60 },
    [500467] = { 500468, 60 },
    [500469] = { 500470, 60 },
    [500516] = { 500517, 40 },
    [500517] = { 500518, 60 },
    [500557] = { 500558, 60 },
    [500573] = { 500574, 30 },
    [500574] = { 500575, 45 },
    [500575] = { 500360, 60, "3#499010#1" },
    [500576] = { 500082, 70, "3#499009#1" },
    [500599] = { 500600, 40 },
    [500600] = { 500601, 60, "3#499011#1" },
    [500605] = { 500606, 60 },
    [500609] = { 500610, 40 },
    [500610] = { 500611, 60 },
    [500713] = { 500714, 40 },
    [500714] = { 500715, 60 },
    [500764] = { 500765, 40 },
    [500765] = { 500766, 60 },
    [500812] = { 500813, 40 },
    [500813] = { 500814, 60, "3#499001#1" },
    [500815] = { 500816, 60 },
    [500817] = { 500818, 60 },
    [500819] = { 500820, 60 },
    [500896] = { 500897, 60 },
    [500932] = { 500933, 60 },
}

local PET_PARENT = {}
for child, row in pairs(PET_RANK) do
    local evo = row[1]
    if type(evo) == "number" and PET_PARENT[evo] == nil then PET_PARENT[evo] = child end
end
local function hatch_base_pid(pid)
    local seen = {}
    while PET_PARENT[pid] and not seen[pid] do
        seen[pid] = true
        pid = PET_PARENT[pid]
    end
    return pid
end


--------------------------------------------------------------------------------
-- 内部工具函数
--------------------------------------------------------------------------------
local function pget(fn)
    local ok, v = pcall(fn)
    if ok then return v end
    return nil
end

local function gget(name)
    local ok, v = pcall(function() return _G[name] end)
    if ok then return v end
    return nil
end

local function modget(name)
    if type(package) ~= "table" or type(package.loaded) ~= "table" then return nil end
    return package.loaded[name]
end

local function trim(s)
    if type(s) ~= "string" then return "" end
    return (string.gsub(s, "^%s*(.-)%s*$", "%1"))
end

local function safe_str(x)
    if x == nil then return "" end
    local s = tostring(x)
    s = string.gsub(s, "[\t\r\n]", " ")
    return s
end

local function lower_str(x)
    local ok, s = pcall(function() return string.lower(tostring(x)) end)
    return ok and s or ""
end

local function resolve_lang(val)
    if val == nil then return nil end
    if type(val) == "string" then
        if val == "" then return nil end
        local lcfg = gget("L_Config")
        if lcfg then
            local r = pget(function() return lcfg:provider(val) end)
            if type(r) == "string" and r ~= "" then return r end
        end
        return val
    end
    if type(val) == "table" then
        local lcfg = gget("L_Config")
        if lcfg then
            local r = pget(function() return lcfg:provider(val) end)
            if type(r) == "string" and r ~= "" then return r end
        end
    end
    return nil
end

-- 轻量 JSON 编码器（正确转义控制字符，保持 UTF-8 原样输出）
local function json_escape(s)
    s = tostring(s)
    s = string.gsub(s, "\\", "\\\\")
    s = string.gsub(s, '"', '\\"')
    s = string.gsub(s, "\b", "\\b")
    s = string.gsub(s, "\f", "\\f")
    s = string.gsub(s, "\n", "\\n")
    s = string.gsub(s, "\r", "\\r")
    s = string.gsub(s, "\t", "\\t")
    s = string.gsub(s, "[%z\1-\31]", function(c)
        return string.format("\\u%04x", string.byte(c))
    end)
    return s
end

local function json_encode(v)
    local t = type(v)
    if v == nil then return "null" end
    if t == "boolean" then return v and "true" or "false" end
    if t == "number" then
        if v ~= v or v == math.huge or v == -math.huge then return "0" end
        if math.type and math.type(v) == "integer" then
            return tostring(v)
        end
        return string.format("%.6g", v)
    end
    if t == "string" then return '"' .. json_escape(v) .. '"' end
    if t == "table" then
        local is_arr = true
        local max_i = 0
        local count = 0
        for k in next, v do
            count = count + 1
            if type(k) ~= "number" or k <= 0 or math.floor(k) ~= k then
                is_arr = false
                break
            end
            if k > max_i then max_i = k end
        end
        if is_arr and max_i == count then
            local parts = {}
            for i = 1, count do parts[i] = json_encode(v[i]) end
            return "[" .. table.concat(parts, ",") .. "]"
        else
            local parts = {}
            for k, iv in next, v do
                parts[#parts + 1] = '"' .. json_escape(k) .. '":' .. json_encode(iv)
            end
            return "{" .. table.concat(parts, ",") .. "}"
        end
    end
    return '"' .. json_escape(tostring(v)) .. '"'
end

--------------------------------------------------------------------------------
-- 状态存储
--------------------------------------------------------------------------------
-- 大世界可自动捕捉物种：capture_points.generated.hpp 里有 kind=f 且 hasAppear=0 的固定点
-- 没在这个表里、又不能进化却能用蛋出的缺口，只做手孵提示，不自动孵化
local WORLD_CAPTURE_SPECIES = { [500001]=true, [500002]=true, [500003]=true, [500005]=true, [500006]=true, [500007]=true, [500023]=true, [500024]=true, [500025]=true, [500035]=true, [500037]=true, [500038]=true, [500040]=true, [500041]=true, [500043]=true, [500044]=true, [500045]=true, [500046]=true, [500047]=true, [500051]=true, [500052]=true, [500053]=true, [500057]=true, [500058]=true, [500064]=true, [500065]=true, [500066]=true, [500067]=true, [500068]=true, [500083]=true, [500084]=true, [500092]=true, [500093]=true, [500095]=true, [500096]=true, [500097]=true, [500098]=true, [500114]=true, [500115]=true, [500117]=true, [500118]=true, [500120]=true, [500126]=true, [500127]=true, [500129]=true, [500130]=true, [500132]=true, [500133]=true, [500134]=true, [500135]=true, [500138]=true, [500139]=true, [500140]=true, [500147]=true, [500148]=true, [500156]=true, [500157]=true, [500158]=true, [500164]=true, [500165]=true, [500166]=true, [500173]=true, [500174]=true, [500175]=true, [500179]=true, [500180]=true, [500181]=true, [500185]=true, [500186]=true, [500187]=true, [500206]=true, [500207]=true, [500208]=true, [500209]=true, [500213]=true, [500214]=true, [500215]=true, [500216]=true, [500220]=true, [500247]=true, [500248]=true, [500249]=true, [500254]=true, [500255]=true, [500256]=true, [500293]=true, [500294]=true, [500295]=true, [500313]=true, [500353]=true, [500354]=true, [500355]=true, [500357]=true, [500358]=true, [500360]=true, [500365]=true, [500366]=true, [500367]=true, [500368]=true, [500369]=true, [500370]=true, [500371]=true, [500399]=true, [500419]=true, [500420]=true, [500421]=true, [500467]=true, [500468]=true, [500469]=true, [500470]=true, [500516]=true, [500517]=true, [500518]=true, [500557]=true, [500558]=true, [500573]=true, [500574]=true, [500575]=true, [500576]=true, [500599]=true, [500600]=true, [500601]=true, [500605]=true, [500606]=true, [500713]=true, [500714]=true, [500715]=true, [500812]=true, [500813]=true, [500817]=true, [500818]=true, [500819]=true, [500820]=true, [500896]=true, [500897]=true, [500932]=true, [500933]=true }
-- 用户确认：以下大世界没有对应奇波、没有其他来源，只能孵蛋（或孵出基础形态后进化）
-- 图鉴编号 NO.1–9 / 157–158 / 166–167 / 176–186 / 190–195 / 198（不含 A 后缀变体）
local HATCH_ONLY_SPECIES = { [500026]=true, [500054]=true, [500055]=true, [500056]=true, [500069]=true, [500070]=true, [500079]=true, [500080]=true, [500081]=true, [500110]=true, [500111]=true, [500167]=true, [500168]=true, [500244]=true, [500245]=true, [500246]=true, [500258]=true, [500259]=true, [500260]=true, [500261]=true, [500262]=true, [500263]=true, [500319]=true, [500320]=true, [500609]=true, [500610]=true, [500611]=true, [500764]=true, [500765]=true, [500766]=true, [500871]=true, [500020]=true}
local EGG_ONLY_SPECIES = HATCH_ONLY_SPECIES
-- 用户说明：图鉴编号带 A/B 后缀的是好感度 / 剧情赠送奇波，不算大世界缺口，也不手孵
local GIFT_ONLY_SPECIES = { [500072]=true, [500091]=true, [500296]=true, [500297]=true, [500298]=true, [500309]=true, [500356]=true, [500490]=true, [500544]=true, [500639]=true, [500747]=true, [500748]=true, [500750]=true, [500751]=true, [500752]=true, [500753]=true, [500754]=true, [500755]=true }
-- 用户补充：库库 / 火岩灵能抓（它们没有 f+appear0 的可抓点：库库 w、火岩灵是带条件 f）
local EXTRA_CAPTURE_SPECIES = { [500304]=true, [500211]=true }
-- 用户说明：NO.196 / NO.197 是特殊 Boss 奇波，每周只能星结一次，不走普通捕捉/孵蛋
local SPECIAL_BOSS_SPECIES = { [500537]=true, [500364]=true }
-- 用户说明：NO.199 / NO.200 是周期 Boss 奇波，每周一 / 周四刷新，不走普通自动抓/手孵
local PERIODIC_BOSS_SPECIES = { [500220]=true, [500313]=true }

local state = {
    cfg = {
        farmMode = 0, -- 0=日常委托(银光闪闪Lv1), 1=日渡尘影(塑流圜影Ⅰ)
        dungeonKeyword = "银光闪闪",
        dungeonIdOverride = 0,
        enterMode = 0, -- 0=auto, 1=MultiCampaign, 2=CampaignCreate, 3=EnterEntrust
        excludeWorking = true,
        allowDuplicateSpecies = true,
        swapDelay = 0.35,
        enterWait = 0.80,
        castDelay = 0.15,
        exitWait = 1.00,
        stallLimit = 3,
        autoEvolve = false,
        autoCapture = false,
    },
    running = false,
    phase = "IDLE",
    phaseDetail = "空闲",
    phaseTimer = 0.0,
    totalClock = 0.0,
    pollTimer = 0.0,
    evoAuto = false,
    evoTried = {},
    evoRescanAt = nil,
    evoPageCheckAt = nil,
    evoPageCheckTries = 0,
    hatchAuto = false,
    hatchTried = {},
    hatchRescanAt = nil,
    hatchPending = false,
    hatchPendingChecks = 0,
    hatchLastFree = nil,
    autoFill = false,
    autoFillCaptureWanted = false,
    autoFillCaptureTried = false,
    autoFillEvoTried = false,
    hatchHintCount = 0,
    hatchHints = "",
    completionHints = "",
    autoFillNextAt = 0.0,
    inDungeon = false,
    inAbyss = false,
    abyssUnlocked = false,
    loadingDone = true,
    ctrlValid = false,

    -- 扫描与排班结果
    catalogMap = {},     -- petId -> entry
    catalogList = {},    -- sorted array
    workflow = {},       -- array of { slots={{petId,name,guid,guidStr,cur,target}...}, runs=N }
    summary = {
        catalogTotal = 0,
        doneCount = 0,
        todoCount = 0,
        missingCount = 0,
        noHouseCount = 0,
        eggCanFillCount = 0,
        eggReadyCount = 0,
        evoCanFillCount = 0,
        noPathCount = 0,
        eggOnlyCount = 0,
        hatchHintCount = 0,
        giftOnlyCount = 0,
        specialBossCount = 0,
        periodicBossCount = 0,
        totalBatches = 0,
        totalRuns = 0,
        totalPets = 0,
        idlePets = 0,
        workingPets = 0,
    },

    -- 副本检索结果
    dungeons = {},       -- array of { id, dungeonId, level, name, subName, source, kind, mode }
    resolvedDungeonId = 0,
    resolvedEntrustId = 0,
    resolvedDungeonName = "",
    resolvedDungeonKind = "",
    resolvedEnterMode = 1,
    dungeonDiag = "尚未搜索副本",

    -- 运行时循环状态
    runsCompleted = 0,
    castsConfirmed = 0,
    stallCount = 0,
    lastError = "",
    slotBase = 0,        -- 实机已确认 switchMyPlayerMainControl 为 0-based，仍保留自动校准兜底
    slotBaseCalibrated = false,

    activeBatch = nil,
    activeSlotIdx = 1,
    swapSubStep = "check", -- check -> wait_batch
    swapRetries = 0,
    swapWaitCb = false,
    swapCbDone = false,
    swapCbErr = nil,

    enterAttemptModeIdx = 1,
    enterModeList = {},
    enterRequestSent = false,
    enterLastErr = nil,
    enterSendOk = true,
    workingEnterMode = 0,

    castSubStep = "switch", -- switch -> wait_hero -> fire -> confirm -> after
    castRetries = 0,
    castBaseCool = -1.797667e9,
    castTargetSkillId = 0,
    castHeroGuid = 0,
    castConfirmedInRun = 0,
    castPreSwitchCtrl = nil,
    castPreSwitchEntityId = nil,
    castLastSwitchTime = -10.0,
    castSwitchAttempts = 0,
    castLastFireTime = -10.0,

    exitRequestSent = false,
    exitFallbackSent = false,
    exitPrimaryMethod = "",
    preRunCounts = {},   -- petId -> count

    -- 日渡尘影（深渊 - 塑流圜影Ⅰ）运行时状态
    abyssHeroGuids = {},
    abyssDashCount = 0,
    abyssLastDashTime = -10.0,
    abyssFallbackEnterSent = false,
    abyssFallbackClickSent = false,
    abyssRetryEnterSent = false,
    abyssActivateLogged = false,
    abyssTriggerGoneTime = nil,
    abyssPendingCheck = false,
    abyssRetrySent = false,
    abyssRetrySawReset = false,
    abyssRetryPrePos = nil,
    abyssLastPopupCloseTime = -10.0,
    abyssBuffClosedFor = nil,

    -- 单步模式（只执行一步，完成后回到 IDLE）
    singleStep = nil,    -- nil | "swap" | "enter" | "activate" | "cast" | "retry" | "exit"

    logs = {},
}

local function add_log(msg)
    local ts = pget(function() return CS.System.DateTime.Now:ToString("HH:mm:ss") end) or "--:--:--"
    local line = string.format("[%s] %s", ts, safe_str(msg))
    state.logs[#state.logs + 1] = line
    while #state.logs > MAX_LOGS do
        table.remove(state.logs, 1)
    end
end

local function set_phase(phase, detail)
    state.phase = phase
    state.phaseDetail = detail or phase
    state.phaseTimer = 0.0
    if phase == "ENTER" then
        state.enterRequestSent = false
        state.enterLastErr = nil
        state.enterSendOk = true
    elseif phase == "EXIT" or phase == "ABYSS_QUIT" then
        state.exitRequestSent = false
        state.exitFallbackSent = false
        state.exitPrimaryMethod = ""
    elseif phase == "ABYSS_ENTER" then
        state.enterRequestSent = false
        state.enterLastErr = nil
        state.enterSendOk = true
        state.abyssBuffClosedFor = nil
    elseif phase == "ABYSS_WAIT_READY" then
        state.abyssBuffClosedFor = nil
    elseif phase == "ABYSS_ACTIVATE" then
        state.abyssDashCount = 0
        state.abyssLastDashTime = -10.0
        state.abyssFallbackEnterSent = false
        state.abyssFallbackClickSent = false
        state.abyssRetryEnterSent = false
        state.abyssActivateLogged = false
        state.abyssTriggerGoneTime = nil
    elseif phase == "ABYSS_RETRY" then
        state.abyssRetrySent = false
    elseif phase == "ABYSS_WAIT_RETRY" then
        state.abyssRetrySawReset = false
        state.abyssBuffClosedFor = nil
    end
end

local function get_target_dungeon_id()
    if state.cfg.dungeonIdOverride and state.cfg.dungeonIdOverride > 0 then
        return math.floor(state.cfg.dungeonIdOverride)
    end
    return state.resolvedDungeonId or 0
end

--------------------------------------------------------------------------------
-- 游戏配置表只读提取器（基于 v4 验证的 _LineObj / keyToMethodsMap）
--------------------------------------------------------------------------------
local function extract_tpl_internals(tpl)
    if not tpl then return nil end
    local ok_mt, mt = pcall(getmetatable, tpl)
    if not ok_mt or type(mt) ~= "table" then return nil end
    local idx = rawget(mt, "__index")
    if type(idx) ~= "function" or not (debug and debug.getupvalue) then return nil end
    for i = 1, 10 do
        local ok, name, val = pcall(debug.getupvalue, idx, i)
        if not ok or name == nil then break end
        if name == "data" and type(val) == "table" then
            return val
        end
    end
    return nil
end

local function extract_col_names(cfg_obj)
    local cols = {}
    if type(cfg_obj) ~= "table" then return cols end
    local km = pget(function() return cfg_obj.keyToMethodsMap end)
    if type(km) == "table" then
        for k in next, km do cols[#cols + 1] = tostring(k) end
        table.sort(cols)
        return cols
    end
    local im = pget(function() return cfg_obj.indexMap end)
    if type(im) == "table" then
        for k in next, im do cols[#cols + 1] = tostring(k) end
        table.sort(cols)
        return cols
    end
    return cols
end

local function to_keys_list(cfg_obj, inst_data)
    local keys = {}
    if cfg_obj then
        local ks = pget(function() return cfg_obj:getKeys() end)
        if ks then
            if type(ks) == "table" then
                for _, v in next, ks do keys[#keys + 1] = v end
            else
                local len = pget(function() return ks.Count end) or pget(function() return ks.Length end) or 0
                for i = 0, len - 1 do
                    local v = pget(function() return ks[i] end)
                    if v ~= nil then keys[#keys + 1] = v end
                end
            end
        end
    end
    if #keys == 0 and type(inst_data) == "table" then
        pcall(function()
            for k in pairs(inst_data) do
                keys[#keys + 1] = k
                if #keys >= 20000 then break end
            end
        end)
    end
    return keys
end

local function read_line_obj(row, cols)
    local res = {}
    if row == nil then return res end
    for _, col in ipairs(cols) do
        local v = pget(function() return row[col] end)
        if v ~= nil then res[col] = v end
    end
    if next(res) == nil then
        pcall(function()
            for k, v in pairs(row) do res[tostring(k)] = v end
        end)
    end
    return res
end

local function get_tpl_row_map(getter_name, shell_name)
    local gtpl = gget("L_GameTpl")
    local tpl = (gtpl and type(gtpl[getter_name]) == "function") and pget(function() return gtpl[getter_name](gtpl) end) or nil
    if not tpl then return nil, {}, nil, {} end
    local internals = extract_tpl_internals(tpl)
    local cfg = internals and (internals.luaConfig or internals.config) or (shell_name and modget(shell_name)) or nil
    if type(cfg) == "string" and shell_name then cfg = modget(shell_name) or cfg end
    local inst_data = internals and internals.instance and internals.instance.data or nil
    local cols = extract_col_names(cfg)
    local keys = to_keys_list(cfg, inst_data)
    return tpl, cols, inst_data, keys
end

--------------------------------------------------------------------------------
-- 日渡尘影（深渊）轻量 C# 缓存访问器（严禁 GetTypes）
--------------------------------------------------------------------------------
local abyss_cache = {
    bfInst = nil,
    fi_abyssStore = nil,
    fi_allInteracts = nil,
    fi_curProxy = nil,
    modeNewer = nil,
}

local function ensure_bf_inst()
    if not abyss_cache.bfInst then
        abyss_cache.bfInst = pget(function()
            return CS.System.Enum.ToObject(typeof(CS.System.Reflection.BindingFlags), 52)
        end)
    end
    return abyss_cache.bfInst
end

local function get_abyss_mode_newer()
    if not abyss_cache.modeNewer then
        abyss_cache.modeNewer = pget(function() return CS.Protocal.Cs.AbyssModeType.AbyssModeNewer end)
    end
    return abyss_cache.modeNewer
end

local function get_abyss_mgr()
    return pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld.abyssMgr end)
end

local function get_abbys_store()
    local mgr = get_abyss_mgr()
    if not mgr then return nil end
    local bf = ensure_bf_inst()
    if not bf then return nil end
    if not abyss_cache.fi_abyssStore then
        abyss_cache.fi_abyssStore = pget(function() return mgr:GetType():GetField("m_abyssStore", bf) end)
    end
    if not abyss_cache.fi_abyssStore then return nil end
    return pget(function() return abyss_cache.fi_abyssStore:GetValue(mgr) end)
end

local function check_abyss_unlocked()
    local store = get_abbys_store()
    local mode = get_abyss_mode_newer()
    if not store or not mode then return false end
    local mUnl = pget(function() return store:CheckModeIsUnlock(mode) end)
    local lUnl = pget(function() return store:HasLevelUnlocked(ABYSS_TARGET_LEVEL_ID) end)
    return (mUnl == true) and (lUnl == true)
end

local function get_abyss_proxy_ready()
    local pc = pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld.proxyCenter end)
    local bf = ensure_bf_inst()
    if not pc or not bf then return true end
    if not abyss_cache.fi_curProxy then
        abyss_cache.fi_curProxy = pget(function() return pc:GetType():GetField("curProxy", bf) end)
    end
    if not abyss_cache.fi_curProxy then return true end
    local proxy = pget(function() return abyss_cache.fi_curProxy:GetValue(pc) end)
    if not proxy then return true end
    local started = pget(function() return proxy.started end)
    local prepared = pget(function() return proxy:ProxyPrepared() end)
    return (started == true) and (prepared == true)
end

local function get_player_pos_xyz()
    local pm = gget("L_PlayerManager")
    if not pm then return nil end
    local v = pget(function() return pm:getMainControlEntityPos() end)
    if v == nil then return nil end
    local x = tonumber((pget(function() return v.x end)))
    local y = tonumber((pget(function() return v.y end)))
    local z = tonumber((pget(function() return v.z end)))
    if x == nil or y == nil or z == nil then return nil end
    return { x = x, y = y, z = z }
end

local function obj_dist_xyz(a, b)
    if not a or not b then return nil end
    local dx = a.x - b.x
    local dy = a.y - b.y
    local dz = a.z - b.z
    return math.sqrt(dx * dx + dy * dy + dz * dz)
end

local function find_abyss_combat_trigger()
    local wim = pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld.InteractMgr end)
    local bf = ensure_bf_inst()
    if not wim or not bf then return nil end
    if not abyss_cache.fi_allInteracts then
        abyss_cache.fi_allInteracts = pget(function() return wim:GetType():GetField("m_AllWorldInteracts", bf) end)
    end
    if not abyss_cache.fi_allInteracts then return nil end
    local dict = pget(function() return abyss_cache.fi_allInteracts:GetValue(wim) end)
    if not dict then return nil end
    local cnt = tonumber((pget(function() return dict.Count end))) or 0
    if cnt <= 0 then return nil end
    local en = pget(function() return dict:GetEnumerator() end)
    if not en then return nil end
    local ppos = get_player_pos_xyz()
    local checked = 0
    while checked < 20 do
        checked = checked + 1
        local moved = pget(function() return en:MoveNext() end)
        if not moved then break end
        local cur = pget(function() return en.Current end)
        local obj = cur and pget(function() return cur.Value end) or nil
        if obj then
            local cid = tonumber((pget(function() return obj:GetConfigId() end)))
            local act = pget(function() return obj:GetAction() end)
            local actName = ""
            if act then
                local fn = pget(function() return act:GetType().FullName end)
                if fn then actName = tostring(fn) end
            end
            if cid == ABYSS_TRIGGER_CFG_ID
               or string.find(actName, "SetWorldObjComplete", 1, true)
               or string.find(actName, "AbbysAction", 1, true) then
                local sid = tonumber((pget(function() return obj:GetSID() end))) or 0
                local canT = pget(function() return obj.CanTrigger end) == true
                local wp = pget(function() return obj:GetWorldPosition() end)
                local dist = nil
                if wp and ppos then
                    local wx = tonumber((pget(function() return wp.x end)))
                    local wy = tonumber((pget(function() return wp.y end)))
                    local wz = tonumber((pget(function() return wp.z end)))
                    if wx and wy and wz then
                        dist = obj_dist_xyz(ppos, { x = wx, y = wy, z = wz })
                    end
                end
                return obj, sid, dist, canT, actName
            end
        end
    end
    return nil
end

--------------------------------------------------------------------------------
-- 场景与战斗状态检测
--------------------------------------------------------------------------------
local function query_scene_status()
    local aw = pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld end)
    local dmgr = aw and pget(function() return aw.DungeonMgr end) or nil
    local in_dungeon = false
    if dmgr then
        in_dungeon = pget(function() return dmgr:CheckIsDungeonScene() end) == true
    end
    local amgr = get_abyss_mgr()
    local in_abyss = false
    if amgr then
        in_abyss = pget(function() return amgr.isInAbyss end) == true
    end
    local loading_done = true
    local wsm = gget("C_WorldSceneManager")
    if wsm and pget(function() return wsm.IsLoadingComplete end) ~= nil then
        local r = pget(function() return wsm.IsLoadingComplete() end)
        if r ~= nil then loading_done = (r == true) end
    end
    local bw = pget(function() return CS.Lens.Gameplay.Modules.BigWorld end)
    local ctrl = bw and pget(function() return bw.EntityManager.ControllingHeroEntity end) or nil
    local ctrl_valid = (ctrl ~= nil) and (pget(function() return ctrl:IsValid() end) == true)
    state.inDungeon = in_dungeon
    state.inAbyss = in_abyss
    state.loadingDone = loading_done
    state.ctrlValid = ctrl_valid
    return in_dungeon, loading_done, ctrl_valid, ctrl, dmgr, in_abyss
end

--------------------------------------------------------------------------------
-- 读取奇波图鉴主动技能任务 + 奇波小屋库存 + 排班工作流
--------------------------------------------------------------------------------
local function read_task_chain_target(task_tpl, start_tid)
    local cur_tid = start_tid
    local target = DEFAULT_TARGET_COUNT
    local last_tid = start_tid
    local seen = {}
    for _ = 1, 20 do
        if not cur_tid or cur_tid == 0 or seen[cur_tid] then break end
        seen[cur_tid] = true
        last_tid = cur_tid
        local row = pget(function() return task_tpl:getTplById(cur_tid) end)
        if not row then break end
        local cond = pget(function() return row.taskcondition end)
        if cond then
            local c3 = pget(function() return cond[3] end)
            if type(c3) == "number" and c3 > 0 then
                target = c3
            end
        end
        local nxt = pget(function() return row.nextTaskId end)
        if not nxt or nxt == 0 then break end
        cur_tid = nxt
    end
    return target, last_tid
end

local function extract_name_from_taskname(txt)
    if type(txt) ~= "string" then return nil end
    local m = string.match(txt, "累计释放(.-)主动战斗技能")
    if m and m ~= "" then return m end
    return nil
end

-- 图鉴编号（kibo_sources.json 的 codex）：用于严格按图鉴编号升序排班A/B 后缀变体同号
local PET_CODEX = {
    [500001]=56, [500002]=32, [500003]=33, [500004]=34, [500005]=20, [500006]=21, [500007]=22, [500020]=81,
    [500021]=82, [500022]=83, [500023]=12, [500024]=13, [500025]=146, [500026]=192, [500035]=39, [500037]=78,
    [500038]=79, [500039]=80, [500040]=160, [500041]=161, [500042]=162, [500043]=168, [500044]=169, [500045]=170,
    [500046]=43, [500047]=44, [500048]=45, [500051]=103, [500052]=104, [500053]=105, [500054]=184, [500055]=185,
    [500056]=186, [500057]=145, [500058]=87, [500064]=52, [500065]=54, [500066]=112, [500067]=113, [500068]=114,
    [500069]=176, [500070]=177, [500072]=83, [500079]=178, [500080]=179, [500081]=180, [500082]=164, [500083]=100,
    [500084]=101, [500085]=102, [500091]=145, [500092]=55, [500093]=18, [500095]=69, [500096]=70, [500097]=133,
    [500098]=134, [500110]=190, [500111]=191, [500114]=29, [500115]=30, [500116]=31, [500117]=115, [500118]=116,
    [500120]=38, [500123]=40, [500124]=41, [500125]=42, [500126]=23, [500127]=24, [500128]=25, [500129]=66,
    [500130]=67, [500131]=68, [500132]=10, [500133]=57, [500134]=58, [500135]=98, [500137]=99, [500138]=106,
    [500139]=107, [500140]=108, [500147]=26, [500148]=27, [500149]=28, [500156]=49, [500157]=50, [500158]=51,
    [500164]=46, [500165]=47, [500166]=48, [500167]=166, [500168]=167, [500173]=35, [500174]=36, [500175]=37,
    [500179]=119, [500180]=120, [500181]=121, [500185]=171, [500186]=137, [500187]=138, [500206]=62, [500207]=59,
    [500208]=60, [500209]=61, [500211]=131, [500212]=132, [500213]=19, [500214]=124, [500215]=125, [500216]=126,
    [500220]=199, [500231]=147, [500244]=4, [500245]=5, [500246]=6, [500247]=95, [500248]=96, [500249]=97,
    [500254]=142, [500255]=143, [500256]=144, [500258]=1, [500259]=2, [500260]=3, [500261]=7, [500262]=8,
    [500263]=9, [500293]=154, [500294]=155, [500295]=156, [500296]=54, [500297]=12, [500298]=13, [500304]=187,
    [500305]=188, [500306]=189, [500309]=165, [500313]=200, [500319]=157, [500320]=158, [500321]=159, [500353]=53,
    [500354]=117, [500355]=118, [500356]=83, [500357]=76, [500358]=77, [500360]=175, [500364]=197, [500365]=63,
    [500366]=64, [500367]=65, [500368]=71, [500369]=72, [500370]=73, [500371]=86, [500399]=127, [500419]=139,
    [500420]=140, [500421]=141, [500467]=84, [500468]=85, [500469]=90, [500470]=91, [500490]=166, [500516]=151,
    [500517]=152, [500518]=153, [500537]=196, [500544]=184, [500557]=122, [500558]=123, [500573]=172, [500574]=173,
    [500575]=174, [500576]=163, [500599]=128, [500600]=129, [500601]=130, [500602]=94, [500605]=88, [500606]=89,
    [500609]=181, [500610]=182, [500611]=183, [500639]=159, [500713]=109, [500714]=110, [500715]=111, [500747]=49,
    [500748]=11, [500750]=122, [500751]=61, [500752]=127, [500753]=116, [500754]=57, [500755]=200, [500764]=193,
    [500765]=194, [500766]=195, [500812]=148, [500813]=149, [500814]=150, [500815]=92, [500816]=93, [500817]=14,
    [500818]=15, [500819]=74, [500820]=75, [500871]=198, [500896]=16, [500897]=17, [500932]=135, [500933]=136,
}

local function build_workflow_from_list()
    local pool = {}
    for _, e in ipairs(state.catalogList) do
        if not e.isDone and e.remaining > 0 and #e.idleGuids > 0 then
            pool[#pool + 1] = e
        end
    end

    -- 按图鉴编号升序排队；固定一队三只不同图鉴（每槽一个物种）
    table.sort(pool, function(a, b)
        local ca, cb = PET_CODEX[a.petId] or 999999, PET_CODEX[b.petId] or 999999
        if ca ~= cb then return ca < cb end
        return a.petId < b.petId
    end)

    local sim = {}
    for _, e in ipairs(pool) do sim[e.petId] = e.remaining end

    local batches = {}
    local total_runs = 0
    local total_batches = 0

    for _ = 1, 1000 do
        local active = {}
        for _, e in ipairs(pool) do
            if (sim[e.petId] or 0) > 0 then active[#active + 1] = e end
        end
        if #active == 0 then break end

        local slots = {}
        for i = 1, math.min(3, #active) do
            local e = active[i]
            local guid = e.idleGuids[1]
            slots[#slots + 1] = {
                petId = e.petId,
                name = e.name,
                guid = guid,
                guidStr = tostring(guid),
                cur = e.count,
                target = e.target,
                simRem = sim[e.petId],
            }
        end

        -- 跑 runs 轮后，本队里剩余最小的那个物种刚好满50；它的槽位下一批由后续编号补上，
        -- 其余没满的物种继续留在队里（滚动窗口）
        local runs = 1e9
        for _, sl in ipairs(slots) do
            local r = math.ceil(sim[sl.petId])
            if r < 1 then r = 1 end
            if r < runs then runs = r end
        end
        if runs == 1e9 then runs = 1 end

        for _, sl in ipairs(slots) do
            sim[sl.petId] = math.max(0, sim[sl.petId] - runs)
        end

        total_batches = total_batches + 1
        total_runs = total_runs + runs
        if #batches < MAX_PREVIEW_BATCHES then
            batches[#batches + 1] = { index = total_batches, slots = slots, runs = runs }
        end
    end

    state.workflow = batches
    state.summary.totalBatches = total_batches
    state.summary.totalRuns = total_runs
end

-- 从 entry.tasks 中选取最新/最高进度的 13081 主动技能任务（避免多阶段哈希表遍历命中旧阶段）
local function pick_active_skill_task(entry, task_tpl)
    if type(entry) ~= "table" or type(entry.tasks) ~= "table" or not task_tpl then
        return nil, nil
    end
    local best_t, best_row = nil, nil
    local best_done = false
    local best_cnt = -1
    local best_tid = -1
    for _, t in next, entry.tasks do
        if type(t) == "table" and t.task_id then
            local row = pget(function() return task_tpl:getTplById(t.task_id) end)
            local cond = row and pget(function() return row.taskcondition end) or nil
            local c1 = cond and pget(function() return cond[1] end) or nil
            if c1 == ACTIVE_SKILL_COND_ID then
                local cnt = tonumber(t.count) or 0
                local tid = tonumber(t.task_id) or 0
                local next_tid = pget(function() return row.nextTaskId end) or 0
                local tgt = read_task_chain_target(task_tpl, t.task_id)
                local done = (cnt >= tgt) or (t.complete == true and next_tid == 0)
                local better = false
                if best_t == nil then
                    better = true
                elseif done ~= best_done then
                    better = done
                elseif cnt ~= best_cnt then
                    better = (cnt > best_cnt)
                elseif tid > best_tid then
                    better = true
                end
                if better then
                    best_t, best_row = t, row
                    best_done, best_cnt, best_tid = done, cnt, tid
                end
            end
        end
    end
    return best_t, best_row
end

local egg_name_cache = {}
local function get_egg_name(gtpl, cid)
    if egg_name_cache[cid] then return egg_name_cache[cid] end
    local name = ""
    if gtpl then
        local egg_tpl = pget(function() return gtpl:getPetEggTpl() end)
        if egg_tpl then
            local row = pget(function() return egg_tpl:getTplById(cid) end)
            if row then
                local v = pget(function() return egg_tpl:getName(row) end)
                if type(v) == "string" then name = v end
            end
        end
    end
    if name == "" then name = "蛋#" .. tostring(cid) end
    egg_name_cache[cid] = name
    return name
end

function M.scan(quiet)
    local cstore = gget("L_CatalogStore")
    local pstore = gget("L_PetStore")
    local gtpl = gget("L_GameTpl")

    if not cstore or not cstore.data or type(cstore.data.petCatalog) ~= "table" then
        state.lastError = "图鉴数据 L_CatalogStore.data.petCatalog 不可用"
        if not quiet then add_log(state.lastError) end
        return false
    end
    if not pstore or type(pstore.getPetList) ~= "function" then
        state.lastError = "奇波数据 L_PetStore:getPetList 不可用"
        if not quiet then add_log(state.lastError) end
        return false
    end
    local task_tpl = gtpl and pget(function() return gtpl:getIconographyTaskTpl() end) or nil
    if not task_tpl then
        state.lastError = "IconographyTaskTpl 不可用"
        if not quiet then add_log(state.lastError) end
        return false
    end
    local pet_tpl = gtpl and pget(function() return gtpl:getPetTpl() end) or nil

    -- 1. 扫描奇波小屋库存
    local by_pid = {} -- petId -> { idle = {}, working = 0, name = "" }
    local total_pets, idle_pets, working_pets = 0, 0, 0
    local pet_list = pget(function() return pstore:getPetList() end)
    local formation_guids = {}
    do
        local fmgr, fType, fIdx = get_formation_ctx()
        if fmgr then
            for s = 1, 3 do
                local gg = pget(function() return fmgr:getFormationPosPetGuid(fType, fIdx, s) end)
                if gg and gg ~= 0 then formation_guids[tostring(gg)] = true end
            end
        end
    end
    if type(pet_list) == "table" then
        for _, p in next, pet_list do
            if type(p) == "table" then
                local pid = pget(function() return p.petId end) or pget(function() return p.id end)
                local gid = pget(function() return p.guid end)
                if pid and gid then
                    total_pets = total_pets + 1
                    local rec = by_pid[pid]
                    if not rec then
                        rec = { idle = {}, working = 0, name = "" }
                        by_pid[pid] = rec
                    end
                    if rec.name == "" then
                        local pn = pget(function() return p.pet_name end)
                        if type(pn) == "string" and pn ~= "" then rec.name = pn end
                    end
                    local ws = pget(function() return p.work_status end)
                    local wb = pget(function() return p.work_build end)
                    local iw = (type(p.isWorking) == "function") and (pget(function() return p:isWorking() end) == true) or false
                    local busy = (ws ~= nil and ws ~= 0) or (wb ~= nil and wb ~= 0) or iw
                    if busy then
                        rec.working = rec.working + 1
                        working_pets = working_pets + 1
                        if not state.cfg.excludeWorking then
                            rec.idle[#rec.idle + 1] = gid
                        end
                    else
                        idle_pets = idle_pets + 1
                        rec.idle[#rec.idle + 1] = gid
                    end
                end
            end
        end
    end
    for _, rec in next, by_pid do
        table.sort(rec.idle, function(a, b) return tostring(a) < tostring(b) end)
    end

    -- 2. 扫描图鉴主动技能任务 (cond[1] == 13081)
    local map = {}
    local list = {}
    local done_cnt, todo_cnt, missing_cnt, no_house_cnt = 0, 0, 0, 0

    for pid, entry in next, cstore.data.petCatalog do
        if type(entry) == "table" and type(entry.tasks) == "table" then
            local skill_task, skill_row = pick_active_skill_task(entry, task_tpl)
            if skill_task and skill_row then
                local cur_count = tonumber(skill_task.count) or 0
                local target_count = read_task_chain_target(task_tpl, skill_task.task_id)
                local next_tid = pget(function() return skill_row.nextTaskId end) or 0
                local is_done = (cur_count >= target_count) or (skill_task.complete == true and next_tid == 0)
                local remaining = is_done and 0 or math.max(0, target_count - cur_count)

                -- 物种名称解析
                local name = ""
                if pet_tpl then
                    local prow = pget(function() return pet_tpl:getTplById(pid) end)
                    if prow then
                        local nm = pget(function() return pet_tpl:getName(prow) end)
                        if type(nm) == "string" and nm ~= "" then name = nm end
                    end
                end
                local rec = by_pid[pid]
                if name == "" and rec and rec.name ~= "" then name = rec.name end
                if name == "" then
                    local tn = resolve_lang(pget(function() return skill_row.taskname end))
                    local extracted = extract_name_from_taskname(tn)
                    if extracted then name = extracted end
                end
                if name == "" then name = "Pet#" .. tostring(pid) end

                local idle_guids = rec and rec.idle or {}
                local working_n = rec and rec.working or 0

                if is_done then
                    done_cnt = done_cnt + 1
                else
                    if #idle_guids > 0 then
                        todo_cnt = todo_cnt + 1
                    else
                        missing_cnt = missing_cnt + 1
                        if rec == nil then no_house_cnt = no_house_cnt + 1 end
                    end
                end

                local item = {
                    petId = pid,
                    codex = PET_CODEX[pid] or 0,
                    name = name,
                    taskId = skill_task.task_id,
                    count = cur_count,
                    target = target_count,
                    remaining = remaining,
                    isDone = is_done,
                    idleGuids = idle_guids,
                    idleCount = #idle_guids,
                    workingCount = working_n,
                    noHouse = (rec == nil),
                }
                map[pid] = item
                list[#list + 1] = item
            end
        end
    end

    -- 3. 标注「小屋没有」目标的补齐途径：袋中蛋 / 可直接进化的前体
    local missing_set = {}
    for _, it in ipairs(list) do
        if not it.isDone and it.noHouse then missing_set[it.petId] = it end
    end
    local egg_fill_cnt, evo_fill_cnt = 0, 0
    local eggs = pget(function() return pstore:getPetEggList() end)
    if type(eggs) == "table" then
        for _, e in pairs(eggs) do
            local cid = tonumber(type(e) == "table" and (e.configId or e.config_id) or nil)
            local pool = cid and EGG_POOL[cid]
            if pool then
                local hatch_state = tonumber(e.hatch_state) or 0
                for tid in pairs(pool) do
                    local it = missing_set[tid]
                    if it then
                        it.eggCount = (it.eggCount or 0) + 1
                        if e.lock_state ~= true then
                            if hatch_state == 0 then
                                it.eggIdleCount = (it.eggIdleCount or 0) + 1
                                it.eggGuids = it.eggGuids or {}
                                it.eggGuids[#it.eggGuids + 1] = { guid = e.guid, configId = cid }
                            elseif hatch_state == 1 or hatch_state == 2 then
                                it.eggQueuedCount = (it.eggQueuedCount or 0) + 1
                            end
                        end
                    end
                end
            end
        end
    end
    if type(pet_list) == "table" then
        for _, p in next, pet_list do
            if type(p) == "table" then
                local gid = pget(function() return p.guid end)
                local pid = tonumber(pget(function() return p.petId end) or pget(function() return p.id end))
                local rr = pid and PET_RANK[pid]
                local target = rr and missing_set[rr[1]]
                -- Never auto-evolve a protected pet: locked, working/dispatched, or isWorking().
                local locked = pget(function() return p.lock_state == true end) == true
                local ws = tonumber(pget(function() return p.work_status end) or 0) or 0
                local wb = tonumber(pget(function() return p.work_build end) or 0) or 0
                local iw = (type(p.isWorking) == "function") and (pget(function() return p:isWorking() end) == true) or false
                local protected = locked or ws ~= 0 or wb ~= 0 or iw
                if gid and target and not protected and not formation_guids[tostring(gid)] and pget(function() return pstore:isShowPetBoxEvoReddot(gid) end) then
                    target.evoGuids = target.evoGuids or {}
                    target.evoGuids[#target.evoGuids + 1] = gid
                end
            end
        end
    end
    local egg_ready_cnt = 0
    for _, it in ipairs(list) do
        it.eggCount = it.eggCount or 0
        it.eggIdleCount = it.eggIdleCount or 0
        it.evoCount = it.evoGuids and #it.evoGuids or 0
        it.worldCapture = WORLD_CAPTURE_SPECIES[it.petId] == true
        it.giftOnly = GIFT_ONLY_SPECIES[it.petId] == true
        it.specialBoss = SPECIAL_BOSS_SPECIES[it.petId] == true
        it.periodicBoss = PERIODIC_BOSS_SPECIES[it.petId] == true
        it.forceCapture = EXTRA_CAPTURE_SPECIES[it.petId] == true
        it.worldCapture = it.worldCapture or it.forceCapture
        if HATCH_ONLY_SPECIES[it.petId] then it.worldCapture = false end
        it.acq = ""
        if not it.isDone and it.noHouse then
            if it.evoCount > 0 then it.acq = "evo" end
            if it.eggCount > 0 then it.acq = (it.acq == "" and "egg" or "evo+egg") end
            if it.evoCount > 0 then evo_fill_cnt = evo_fill_cnt + 1 end
            if it.eggCount > 0 then egg_fill_cnt = egg_fill_cnt + 1 end
            if it.eggIdleCount > 0 then egg_ready_cnt = egg_ready_cnt + 1 end
        end
    end
    local egg_only_cnt = 0
    for _, it in ipairs(list) do
        if not it.isDone and it.noHouse and EGG_ONLY_SPECIES[it.petId] then
            it.eggOnly = true
            egg_only_cnt = egg_only_cnt + 1
        end
    end
    local no_path_cnt = 0
    for _, it in ipairs(list) do
        -- 能捕捉的优先捕捉：不再要求蛋=0、可进化=0；所有大世界可抓的无小屋缺口先抓
        if not it.isDone and it.noHouse and it.worldCapture and not it.giftOnly and not it.specialBoss and not it.periodicBoss then
            no_path_cnt = no_path_cnt + 1
        end
    end

    -- 只能孵蛋（用户给的图鉴编号名单）：没小屋、当前不能进化时，只提示可手孵的蛋
    -- 高阶形态追到基础形态的蛋：例 NO.3 萝冠灵狐 -> 小芽狐蛋
    local HATCH_EGGS = {}
    for cid, pool in pairs(EGG_POOL or {}) do
        for pid, weight in pairs(pool) do
            local list = HATCH_EGGS[pid]
            if not list then list = {}; HATCH_EGGS[pid] = list end
            list[#list + 1] = { cid = cid, weight = weight }
        end
    end
    for _, v in pairs(HATCH_EGGS) do
        table.sort(v, function(a, b)
            if a.weight ~= b.weight then return a.weight > b.weight end
            return a.cid < b.cid
        end)
    end
    local hint_lines, hatch_only_cnt = {}, 0
    for _, it in ipairs(list) do
        it.hatchOnly = HATCH_ONLY_SPECIES[it.petId] == true
        local base = hatch_base_pid(it.petId)
        local cands = HATCH_EGGS[base]
        it.eggSource = (cands ~= nil and #cands > 0)
        local can_hatch_hint = it.hatchOnly or it.specialBoss or it.periodicBoss or (it.worldCapture and not it.giftOnly)
        if not it.isDone and it.noHouse and it.evoCount == 0 and can_hatch_hint then
            local parts, seen, shown = {}, {}, 0
            if cands then
                for i = 1, #cands do
                    local c = cands[i]
                    if c.weight >= 100 then
                        local nm = get_egg_name(gtpl, c.cid)
                        if not seen[nm] then
                            seen[nm] = true
                            local prob = c.weight >= 10000 and "必出" or string.format("%d%%", math.floor(c.weight / 100 + 0.5))
                            local exch = nm:find("恒光", 1, true) and "，兑换获得" or ""
                            parts[#parts + 1] = string.format("%s(%s%s)", nm, prob, exch)
                            shown = shown + 1
                            if shown >= 5 then break end
                        end
                    end
                end
            end
            local via = base ~= it.petId and "（先孵基础形态再进化）" or ""
            local more = cands and #cands > shown and string.format(" 共%d种候选蛋", #cands) or ""
            local held = it.eggCount > 0 and string.format("；袋中候选蛋%d", it.eggCount) or ""
            if #parts > 0 then
                local prefix = ""
                if it.worldCapture and not it.hatchOnly and not it.specialBoss and not it.periodicBoss then
                    prefix = "【可捕捉，也可孵】"
                end
                hint_lines[#hint_lines + 1] = prefix .. it.name .. " ← " .. table.concat(parts, "、") .. more .. held .. via
                hatch_only_cnt = hatch_only_cnt + 1
            end
        end
    end
    state.hatchHintCount = hatch_only_cnt
    state.hatchHints = table.concat(hint_lines, "\n")
    local gift_only_cnt, special_boss_cnt, periodic_boss_cnt = 0, 0, 0
    for _, it in ipairs(list) do
        if not it.isDone and it.noHouse then
            if it.giftOnly then gift_only_cnt = gift_only_cnt + 1 end
            if it.specialBoss then special_boss_cnt = special_boss_cnt + 1 end
            if it.periodicBoss then periodic_boss_cnt = periodic_boss_cnt + 1 end
        end
    end

    table.sort(list, function(a, b)
        if a.isDone ~= b.isDone then return not a.isDone end
        if (a.idleCount > 0) ~= (b.idleCount > 0) then return a.idleCount > 0 end
        if a.remaining ~= b.remaining then return a.remaining > b.remaining end
        return a.petId < b.petId
    end)

    state.catalogMap = map
    state.catalogList = list
    state.summary = {
        catalogTotal = #list,
        doneCount = done_cnt,
        todoCount = todo_cnt,
        missingCount = missing_cnt,
        noHouseCount = no_house_cnt,
        eggCanFillCount = egg_fill_cnt,
        eggReadyCount = egg_ready_cnt,
        evoCanFillCount = evo_fill_cnt,
        noPathCount = no_path_cnt,
        eggOnlyCount = egg_only_cnt,
        hatchHintCount = hatch_only_cnt,
        giftOnlyCount = gift_only_cnt,
        specialBossCount = special_boss_cnt,
        periodicBossCount = periodic_boss_cnt,
        totalBatches = 0,
        totalRuns = 0,
        totalPets = total_pets,
        idlePets = idle_pets,
        workingPets = working_pets,
    }
    build_workflow_from_list()
    state.abyssUnlocked = check_abyss_unlocked()
    state.lastError = ""
    if not quiet then
        add_log(string.format("扫描完成：图鉴%d只(满%d / 待刷%d / 缺闲置%d，其中小屋没有%d)，小屋%d只(闲置%d / 打工%d)，预计%d批 / %d轮",
            #list, done_cnt, todo_cnt, missing_cnt, no_house_cnt, total_pets, idle_pets, working_pets,
            state.summary.totalBatches, state.summary.totalRuns))
    end
    return true
end

-- 仅快速刷新指定几只奇波的实时图鉴计数（用于进退本核对）
local function refresh_pet_counts(pids)
    local cstore = gget("L_CatalogStore")
    local gtpl = gget("L_GameTpl")
    local task_tpl = gtpl and pget(function() return gtpl:getIconographyTaskTpl() end) or nil
    if not cstore or not cstore.data or not cstore.data.petCatalog or not task_tpl then return end
    local pc = cstore.data.petCatalog
    for _, pid in ipairs(pids) do
        local entry = pc[pid]
        local item = state.catalogMap[pid]
        if entry and entry.tasks and item then
            local t, row = pick_active_skill_task(entry, task_tpl)
            if t and row then
                item.count = tonumber(t.count) or 0
                item.taskId = t.task_id
                local next_tid = pget(function() return row.nextTaskId end) or 0
                item.isDone = (item.count >= item.target) or (t.complete == true and next_tid == 0)
                item.remaining = item.isDone and 0 or math.max(0, item.target - item.count)
            end
        end
    end
end

--------------------------------------------------------------------------------
-- 副本关键词检索（覆盖日常委托/素材本/经验本/多人本/主线委托）
--------------------------------------------------------------------------------
function M.search_dungeons(keyword, return_report)
    keyword = trim(keyword or state.cfg.dungeonKeyword or "银光闪闪")
    if keyword == "" then keyword = "银光闪闪" end

    local gtpl = gget("L_GameTpl")
    if not gtpl then
        state.dungeonDiag = "L_GameTpl 不可用"
        add_log(state.dungeonDiag)
        return false
    end

    local function build_group_name_map(getter_name, shell_name)
        local gmap = {}
        local tpl, cols, inst_data, keys = get_tpl_row_map(getter_name, shell_name)
        if not tpl then return gmap end
        for _, k in ipairs(keys) do
            local row = pget(function() return tpl:getTplById(k) end) or (inst_data and inst_data[k]) or nil
            if row then
                local rd = read_line_obj(row, cols)
                local nm = resolve_lang(rd.name) or resolve_lang(rd.groupName) or resolve_lang(rd.title) or ""
                if nm ~= "" then gmap[k] = nm end
            end
        end
        return gmap
    end

    local multi_groups = build_group_name_map("getMultiDungeonGroupTpl", "multi_dungeon_group_shell")
    local mat_types = build_group_name_map("getDungeonMaterialTypeTpl", "dungeon_material_type_shell")
    local entrust_groups = build_group_name_map("getDungeonEntrustGroupTpl", "dungeon_entrust_group_shell")

    local sources = {
        { getter = "getMultiDungeonTpl", shell = "multi_dungeon_shell", kind = "multi", mode = 1, gmap = multi_groups },
        { getter = "getDungeonMaterialTpl", shell = "dungeon_material_shell", kind = "material", mode = 1, gmap = mat_types },
        { getter = "getDungeonExpTpl", shell = "dungeon_exp_shell", kind = "exp", mode = 1, gmap = nil },
        { getter = "getDungeonTpl", shell = "dungeon_shell", kind = "dungeon", mode = 2, gmap = nil },
        { getter = "getDungeonEntrustTpl", shell = "dungeon_entrust_shell", kind = "entrust", mode = 3, gmap = entrust_groups },
    }

    local matches = {}
    local diag_lines = {
        "KiboSkillAuto Dungeon Scan Report",
        "Keyword: " .. keyword,
        "Time: " .. tostring(pget(function() return CS.System.DateTime.Now:ToString("yyyy-MM-dd HH:mm:ss") end) or ""),
        "",
    }

    for _, src in ipairs(sources) do
        local tpl, cols, inst_data, keys = get_tpl_row_map(src.getter, src.shell)
        diag_lines[#diag_lines + 1] = string.format("== Source: %s (keys=%d, cols=%s) ==", src.getter, #keys, table.concat(cols, ","))
        if tpl then
            local src_hits = 0
            local sample_names = {}
            for _, k in ipairs(keys) do
                local row = pget(function() return tpl:getTplById(k) end) or (inst_data and inst_data[k]) or nil
                if row then
                    local rd = read_line_obj(row, cols)
                    local name = resolve_lang(rd.name) or resolve_lang(rd.dungeonName) or resolve_lang(rd.title) or ""
                    local sub = resolve_lang(rd.subName) or resolve_lang(rd.subTitle) or ""
                    local gid = rd.groupId or rd.dungeonGroupId or rd.group or rd.type or rd.materialType
                    local gname = (src.gmap and gid and src.gmap[gid]) or ""
                    local combined = name .. " " .. sub .. " " .. gname
                    if #sample_names < 5 and name ~= "" then
                        sample_names[#sample_names + 1] = string.format("%s:%s", tostring(k), name)
                    end

                    local hit = string.find(combined, keyword, 1, true) ~= nil
                    if not hit then
                        for _, v in next, rd do
                            local s = resolve_lang(v)
                            if s and string.find(s, keyword, 1, true) then
                                hit = true
                                if name == "" then name = s end
                                break
                            end
                        end
                    end

                    if hit then
                        src_hits = src_hits + 1
                        local did = tonumber(rd.dungeonId or rd.dungeon_id or rd.campaignId or k) or 0
                        local lv = tonumber(rd.level or rd.recommendLevel or rd.diff or rd.difficulty or rd.sortId or 0) or 0
                        local disp_name = (name ~= "" and name or gname)
                        if sub ~= "" then disp_name = disp_name .. " " .. sub end
                        if gname ~= "" and name ~= "" and not string.find(name, gname, 1, true) then
                            disp_name = gname .. " - " .. disp_name
                        end
                        matches[#matches + 1] = {
                            id = tonumber(k) or 0,
                            dungeonId = did > 0 and did or (tonumber(k) or 0),
                            level = lv,
                            name = safe_str(disp_name),
                            source = src.getter,
                            kind = src.kind,
                            mode = src.mode,
                        }
                        diag_lines[#diag_lines + 1] = string.format("  HIT id=%s dungeonId=%s lv=%s name=%s kind=%s",
                            tostring(k), tostring(did), tostring(lv), safe_str(disp_name), src.kind)
                    end
                end
            end
            diag_lines[#diag_lines + 1] = string.format("  hits=%d samples=[%s]", src_hits, table.concat(sample_names, ", "))
        end
    end

    table.sort(matches, function(a, b)
        local la = (a.level > 0) and a.level or 9999
        local lb = (b.level > 0) and b.level or 9999
        if la ~= lb then return la < lb end
        return a.id < b.id
    end)

    state.dungeons = matches
    if #matches > 0 then
        local best = matches[1]
        state.resolvedDungeonId = best.dungeonId
        state.resolvedEntrustId = best.id
        state.resolvedDungeonName = best.name
        state.resolvedDungeonKind = best.kind
        state.resolvedEnterMode = best.mode
        state.dungeonDiag = string.format("命中 %d 条，已选中: id=%d dungeonId=%d lv=%d [%s] %s",
            #matches, best.id, best.dungeonId, best.level, best.kind, best.name)
        add_log(state.dungeonDiag)
    else
        state.resolvedDungeonId = 0
        state.resolvedEntrustId = 0
        state.resolvedDungeonName = ""
        state.resolvedDungeonKind = ""
        state.dungeonDiag = string.format("未在配置表中搜到「%s」，请查看 dungeon_scan.txt 或手动填 dungeonId", keyword)
        add_log(state.dungeonDiag)
    end

    if return_report then
        add_log("已生成副本检索报告（dungeon_scan.txt）")
        return table.concat(diag_lines, "\n") .. "\n"
    end
    return #matches > 0
end

--------------------------------------------------------------------------------
-- 编队换宠 / 副本进出 / 切人放技能
--------------------------------------------------------------------------------
local function get_formation_ctx()
    local fmgr = gget("L_FormationManager")
    if not fmgr then return nil, nil, nil end
    local fType = pget(function() return fmgr:getCurFormationType() end) or 1
    local fIdx = pget(function() return fmgr:getUsingTeamIndex(fType) end) or 1
    return fmgr, fType, fIdx
end

local function find_pet_slot(fmgr, fType, fIdx, guid)
    local target = tostring(guid)
    for s = 1, 3 do
        local g = pget(function() return fmgr:getFormationPosPetGuid(fType, fIdx, s) end)
        if g and g ~= 0 and tostring(g) == target then
            return s
        end
    end
    return nil
end

local function read_cool_time(sk)
    if not sk then return nil end
    local cd = pget(function() return sk.coolDown end)
    if not cd then return nil end
    local ct = pget(function() return cd.coolTime end)
    if not ct then return nil end
    local f = pget(function() return ct:ToFloat() end)
    if type(f) == "number" then return f end
    return nil
end

local function build_enter_mode_list()
    local m = state.cfg.enterMode or 0
    if m == 1 then return {1} end
    if m == 2 then return {2} end
    if m == 3 then return {3} end
    -- auto mode: 优先已锁定有效模式；日常/素材本直接走 MultiCampaign (1) 避免拒包弹窗
    local list = {}
    local seen = {}
    local function push(cand)
        if not seen[cand] then
            seen[cand] = true
            list[#list + 1] = cand
        end
    end
    if state.workingEnterMode and state.workingEnterMode > 0 then
        push(state.workingEnterMode)
    end
    local order = (state.resolvedDungeonKind == "entrust") and {2, 1, 3} or {1, 2, 3}
    for _, cand in ipairs(order) do
        push(cand)
    end
    return list
end

local function make_enter_cb(tag)
    return function(sData, sError)
        pcall(function()
            if type(sError) == "number" and sError ~= 0 then
                state.enterLastErr = sError
                add_log(string.format("进本回包[%s]: err=%s", tag, tostring(sError)))
            else
                add_log(string.format("进本回包[%s]: ok", tag))
            end
        end)
    end
end

local function send_proto_try_fields(lnet, msg_id, label, field_tables, cb)
    local last_err = nil
    for _, item in ipairs(field_tables) do
        local k, v = next(item)
        local ok, err = pcall(function()
            lnet:sendMessage(msg_id, item, cb)
        end)
        if ok then
            add_log(string.format("已发包[%s]: %s=%s", label, tostring(k), tostring(v)))
            return true, k
        end
        last_err = err
    end
    add_log(string.format("发包失败[%s]: %s", label, tostring(last_err)))
    return false, nil
end

local function send_enter_dungeon(mode, target_id)
    local lnet = gget("L_Net")
    local mgc = gget("MsgGenCode")
    if mode == 1 then
        local ms = gget("L_MultiDungeonStore")
        if ms and type(ms.req_CSProtoMultiCampaignCreate) == "function" then
            local cb = make_enter_cb("MultiCampaign#" .. tostring(target_id))
            local ok, err = pcall(function() ms:req_CSProtoMultiCampaignCreate(target_id, cb) end)
            add_log(string.format("尝试进本[MultiCampaign id=%d]: %s", target_id, ok and "已发包" or tostring(err)))
            return ok
        end
        add_log("L_MultiDungeonStore:req_CSProtoMultiCampaignCreate 不可用")
        return false
    elseif mode == 2 then
        if lnet and mgc and mgc.CSProtoEnterEntrust then
            local eid = (state.cfg.dungeonIdOverride and state.cfg.dungeonIdOverride > 0)
                and target_id
                or ((state.resolvedEntrustId and state.resolvedEntrustId > 0) and state.resolvedEntrustId or target_id)
            local cb = make_enter_cb("EnterEntrust#" .. tostring(eid))
            local ok = send_proto_try_fields(lnet, mgc.CSProtoEnterEntrust,
                "EnterEntrust#" .. tostring(eid),
                { { entrust_id = eid }, { entrustId = eid } }, cb)
            return ok
        end
        add_log("MsgGenCode.CSProtoEnterEntrust 不可用")
        return false
    elseif mode == 3 then
        local aw = pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld end)
        local dmgr = aw and pget(function() return aw.DungeonMgr end) or nil
        if dmgr and pget(function() return dmgr.CreateDungeon end) ~= nil then
            local ok, err = pcall(function() dmgr:CreateDungeon(target_id, 1, nil) end)
            if ok then
                add_log(string.format("尝试进本[CreateDungeon id=%d]: 已调用", target_id))
                return true
            end
            add_log("CreateDungeon 调用失败: " .. tostring(err))
        end
        if lnet and mgc and mgc.CSProtoCampaignCreate then
            local did = target_id
            local cb = make_enter_cb("CampaignCreate#" .. tostring(did))
            local ok = send_proto_try_fields(lnet, mgc.CSProtoCampaignCreate,
                "CampaignCreate#" .. tostring(did),
                { { group_id = did, difficulty = 1 }, { groupId = did, difficulty = 1 } }, cb)
            return ok
        end
        add_log("CreateDungeon 与 CSProtoCampaignCreate 均不可用")
        return false
    end
    return false
end

local function send_exit_dungeon(fallback)
    local aw = pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld end)
    local dmgr = aw and pget(function() return aw.DungeonMgr end) or nil
    local ms = gget("L_MultiDungeonStore")
    local use_multi_quit = (state.workingEnterMode == 1)
        or (state.resolvedEnterMode == 1)
        or (state.resolvedDungeonKind == "material")
        or (state.resolvedDungeonKind == "multi")

    if not fallback then
        if use_multi_quit and ms and type(ms.req_CSProtoMultiCampaignQuit) == "function" then
            local ok = pcall(function() ms:req_CSProtoMultiCampaignQuit(function() end) end)
            if ok then
                state.exitPrimaryMethod = "multi_quit"
                add_log("已请求退本: req_CSProtoMultiCampaignQuit()")
                return true
            end
        end
        if dmgr and pget(function() return dmgr.ReqExitDungeon end) ~= nil then
            local ok, err = pcall(function() dmgr:ReqExitDungeon(nil) end)
            if ok then
                state.exitPrimaryMethod = "req_exit"
                add_log("已请求退本: DungeonMgr:ReqExitDungeon(nil)")
                return true
            end
            add_log("ReqExitDungeon 失败: " .. tostring(err))
        end
        if dmgr and pget(function() return dmgr.ExitDungeon end) ~= nil then
            local ok, err = pcall(function() dmgr:ExitDungeon(false) end)
            if ok then
                state.exitPrimaryMethod = "exit_dungeon"
                add_log("已请求退本: DungeonMgr:ExitDungeon(false)")
                return true
            end
            add_log("ExitDungeon 失败: " .. tostring(err))
        end
        if ms and type(ms.req_CSProtoMultiCampaignQuit) == "function" then
            local ok = pcall(function() ms:req_CSProtoMultiCampaignQuit(function() end) end)
            if ok then
                state.exitPrimaryMethod = "multi_quit"
                add_log("已请求退本: req_CSProtoMultiCampaignQuit()")
                return true
            end
        end
        return false
    end

    -- 兜底退本（跳过主路径已发过的请求）
    local ok_any = false
    if state.exitPrimaryMethod ~= "req_exit" and dmgr and pget(function() return dmgr.ReqExitDungeon end) ~= nil then
        local ok = pcall(function() dmgr:ReqExitDungeon(nil) end)
        if ok then ok_any = true; add_log("兜底退本: DungeonMgr:ReqExitDungeon(nil)") end
    end
    if state.exitPrimaryMethod ~= "exit_dungeon" and dmgr and pget(function() return dmgr.ExitDungeon end) ~= nil then
        local ok = pcall(function() dmgr:ExitDungeon(false) end)
        if ok then ok_any = true; add_log("兜底退本: DungeonMgr:ExitDungeon(false)") end
    end
    if state.exitPrimaryMethod ~= "multi_quit" and ms and type(ms.req_CSProtoMultiCampaignQuit) == "function" then
        local ok = pcall(function() ms:req_CSProtoMultiCampaignQuit(function() end) end)
        if ok then ok_any = true; add_log("兜底退本: req_CSProtoMultiCampaignQuit()") end
    end
    return ok_any
end

local function snapshot_batch_counts()
    state.preRunCounts = {}
    if not state.activeBatch then return end
    local seen = {}
    local pids = {}
    for _, sl in ipairs(state.activeBatch.slots) do
        if not seen[sl.petId] then
            seen[sl.petId] = true
            pids[#pids + 1] = sl.petId
        end
    end
    refresh_pet_counts(pids)
    for _, pid in ipairs(pids) do
        local it = state.catalogMap[pid]
        state.preRunCounts[pid] = it and it.count or 0
    end
end

local function prepare_next_batch()
    M.scan(true)
    if #state.workflow == 0 then
        return false
    end
    state.activeBatch = state.workflow[1]
    state.activeSlotIdx = 1
    state.swapSubStep = "check"
    state.swapRetries = 0
    local parts = {}
    for i, sl in ipairs(state.activeBatch.slots) do
        parts[#parts + 1] = string.format("%d:%s(%d/%d)", i, sl.name, sl.cur, sl.target)
    end
    add_log("切换工作流批次：" .. table.concat(parts, " | ") .. string.format(" [预计%d轮]", state.activeBatch.runs))
    return true
end

local function finish_single_step(msg)
    state.singleStep = nil
    state.running = false
    set_phase("IDLE", msg or "单步完成")
    add_log(msg or "单步完成")
end

--------------------------------------------------------------------------------
-- 状态机单帧驱动
--------------------------------------------------------------------------------
local function step_swap(dt)
    local batch = state.activeBatch
    if not batch or not batch.slots or #batch.slots == 0 then
        if state.singleStep == "swap" then return finish_single_step("无可用排班批次") end
        if not prepare_next_batch() then
            if not M.try_auto_fill_after_farm() then
                M.stop("全部可刷奇波已完成！")
            end
        end
        return
    end

    local fmgr, fType, fIdx = get_formation_ctx()
    if not fmgr then
        state.lastError = "L_FormationManager 不可用"
        M.stop(state.lastError)
        return
    end

    local can_chg = pget(function() return fmgr:checkCanChangeFormation() end)
    if can_chg == false then
        M.stop("当前状态不可更换编队（可能在飞行/滑翔或受限状态）")
        return
    end

    local pos_data = pget(function() return fmgr:getFormationPosData(fType, fIdx) end)
    if type(pos_data) ~= "table" or #pos_data == 0 then
        M.stop("无法读取当前编队角色槽位 getFormationPosData")
        return
    end

    local slot_count = math.min(#batch.slots, #pos_data)
    local function all_matched()
        for i = 1, slot_count do
            if pos_data[i] and pos_data[i] ~= 0 then
                local cur = pget(function() return fmgr:getFormationPosPetGuid(fType, fIdx, i) end)
                if not cur or cur == 0 or tostring(cur) ~= tostring(batch.slots[i].guid) then
                    return false
                end
            end
        end
        return true
    end

    if state.swapSubStep == "check" then
        if all_matched() then
            if state.singleStep == "swap" then
                return finish_single_step("单步换宠完成（队列奇波已就位）")
            end
            snapshot_batch_counts()
            state.enterAttemptModeIdx = 1
            state.enterModeList = build_enter_mode_list()
            set_phase("ENTER", "准备进入副本")
            return
        end

        local assigned = {}
        for i = 1, slot_count do
            if pos_data[i] and pos_data[i] ~= 0 then
                assigned[tostring(batch.slots[i].guid)] = true
            end
        end

        local wearPets = {}
        for i = 1, #pos_data do
            local h = pos_data[i]
            local pguid = 0
            if i <= slot_count and h and h ~= 0 then
                pguid = batch.slots[i].guid
            else
                local curp = pget(function() return fmgr:getFormationPosPetGuid(fType, fIdx, i) end) or 0
                if curp ~= 0 and assigned[tostring(curp)] then
                    curp = 0
                end
                pguid = curp
            end
            wearPets[i] = { hero_guid = h, pet_guid = pguid }
        end

        state.swapCbDone = false
        local ok, err = pcall(function()
            fmgr:req_quickChangeGroup(fType, fIdx, wearPets, function() state.swapCbDone = true end)
        end)
        if not ok then
            add_log("批量换宠调用失败: " .. tostring(err))
            state.swapRetries = state.swapRetries + 1
            if state.swapRetries >= 3 then
                M.stop("批量换宠调用失败次数过多")
            end
            return
        end
        state.swapSubStep = "wait_batch"
        state.phaseTimer = 0.0
    elseif state.swapSubStep == "wait_batch" then
        if all_matched() and state.phaseTimer >= state.cfg.swapDelay then
            local parts = {}
            for i = 1, slot_count do
                parts[#parts + 1] = string.format("%d:%s", i, batch.slots[i].name)
            end
            add_log("批量换宠完成：" .. table.concat(parts, " | "))
            state.swapRetries = 0
            state.swapSubStep = "check"
            state.phaseTimer = 0.0
            if state.singleStep == "swap" then
                return finish_single_step("单步换宠完成")
            end
            snapshot_batch_counts()
            state.enterAttemptModeIdx = 1
            state.enterModeList = build_enter_mode_list()
            set_phase("ENTER", "准备进入副本")
        elseif state.phaseTimer >= 3.5 then
            state.swapRetries = state.swapRetries + 1
            if state.swapRetries >= 3 then
                local dbg_parts = {}
                for i = 1, slot_count do
                    local cur = pget(function() return fmgr:getFormationPosPetGuid(fType, fIdx, i) end)
                    dbg_parts[#dbg_parts + 1] = string.format("槽%d(期望=%s 实际=%s)",
                        i, tostring(batch.slots[i].guid), tostring(cur))
                end
                add_log("批量换宠超时：" .. table.concat(dbg_parts, ", "))
                M.stop("批量换宠超时，请确认是否处于可换队状态")
            else
                state.swapSubStep = "check"
                state.phaseTimer = 0.0
            end
        end
    end
end

local function step_enter(in_dungeon, loading_done, ctrl_valid)
    local target_id = get_target_dungeon_id()
    if target_id <= 0 then
        M.stop("未指定有效 dungeonId，请先搜索或手动填写")
        return
    end
    if in_dungeon then
        if state.resolvedEnterMode and state.resolvedEnterMode > 0 and state.workingEnterMode ~= state.resolvedEnterMode then
            state.workingEnterMode = state.resolvedEnterMode
            add_log("已锁定有效进本模式: " .. tostring(state.workingEnterMode))
        end
        set_phase("WAIT_IN_DUNGEON", "已进入副本，等待加载就绪")
        return
    end
    if not state.enterRequestSent then
        local mode = state.enterModeList[state.enterAttemptModeIdx] or 1
        state.resolvedEnterMode = mode
        state.enterRequestSent = true
        state.enterLastErr = nil
        state.phaseTimer = 0.0
        state.enterSendOk = send_enter_dungeon(mode, target_id)
        return
    end
    if (not state.enterSendOk and state.phaseTimer >= 0.4)
       or (state.enterLastErr ~= nil and state.phaseTimer >= 0.6)
       or (state.phaseTimer >= 5.0) then
        if state.enterAttemptModeIdx < #state.enterModeList then
            state.enterAttemptModeIdx = state.enterAttemptModeIdx + 1
            local next_mode = state.enterModeList[state.enterAttemptModeIdx]
            add_log(string.format("进本未响应，自动切换尝试模式 %d", next_mode))
            state.enterRequestSent = false
            state.enterLastErr = nil
            state.phaseTimer = 0.0
        else
            if state.singleStep == "enter" then
                return finish_single_step("单步进本超时：请查看 dungeon_scan.txt 或切换进本模式/dungeonId")
            end
            M.stop("进本超时：请先用「单步测试」确认进本模式与 dungeonId")
        end
    end
end

local function step_wait_in_dungeon(in_dungeon, loading_done, ctrl_valid)
    if in_dungeon and loading_done and ctrl_valid then
        if state.phaseTimer >= state.cfg.enterWait then
            if state.singleStep == "enter" then
                return finish_single_step("单步进本成功！")
            end
            state.activeSlotIdx = 1
            state.castSubStep = "switch"
            state.castRetries = 0
            state.castConfirmedInRun = 0
            set_phase("CAST", "释放 3 只奇波主动技能")
        end
    elseif state.phaseTimer >= 25.0 then
        M.stop("等待副本加载超时")
    end
end

local function resolve_abyss_hero_guids()
    local heroes = {}
    local fmgr = gget("L_FormationManager")
    if fmgr then
        local fIdx = pget(function() return fmgr:getUsingTeamIndex(1) end) or 1
        local pos_data = pget(function() return fmgr:getFormationPosData(1, fIdx) end)
        if type(pos_data) == "table" then
            for i = 1, 3 do
                local hg = pos_data[i]
                if hg and hg ~= 0 then
                    heroes[#heroes + 1] = hg
                end
            end
        end
    end
    if #heroes == 0 then
        local store = get_abbys_store()
        local mode = get_abyss_mode_newer()
        if store and mode then
            local snap = pget(function() return store:GetDungeonFormationSnapshot(mode, ABYSS_TARGET_LEVEL_ID) end)
            local ch = (snap and (tonumber((pget(function() return snap.Count end))) or 0) > 0)
                and pget(function() return snap[0] end) or nil
            if not ch then
                local lvData = pget(function() return store.AbbysLevelData end)
                local info = lvData and pget(function() return lvData:GetSingleLevelInfo(mode, ABYSS_TARGET_LEVEL_ID) end) or nil
                ch = info and pget(function() return info:GetChallengeDataByIndex(0) end) or nil
            end
            if ch then
                for i = 0, 2 do
                    local sl = pget(function() return ch:GetTeamSlotData(i) end)
                    local hg = sl and pget(function() return sl.heroGuid end) or nil
                    if hg and hg ~= 0 then
                        heroes[#heroes + 1] = hg
                    end
                end
            end
        end
    end
    state.abyssHeroGuids = heroes
    return heroes
end

local function send_enter_abyss(batch)
    local store = get_abbys_store()
    local mode = get_abyss_mode_newer()
    if not store or not mode then
        add_log("AbbysStore 不可用，无法进入日渡尘影")
        return false
    end
    if not batch or not batch.slots or #batch.slots == 0 then
        add_log("无可用排班批次，无法进入日渡尘影")
        return false
    end
    local heroes = resolve_abyss_hero_guids()
    if #heroes == 0 then
        add_log("未读取到可用角色 GUID，请确认队伍内有角色")
        return false
    end

    local slot_count = math.min(#heroes, #batch.slots)
    local req = nil
    local ok_build, err_build = pcall(function()
        req = CS.Protocal.Cs.CSAbyssChallenge()
        req.mode = mode
        req.abyssLevel = ABYSS_TARGET_LEVEL_ID
        local list = req.challengeLists
        local node = CS.Protocal.Cs.AbyssChallengeNode()
        node.dungeonId = ABYSS_TARGET_DUNGEON_ID
        node.control = heroes[1]
        node.buffId = 0
        for i = 1, slot_count do
            local u = CS.Protocal.Cs.AbyssHeroUnit()
            u.index = i - 1
            local wp = CS.Protocal.Cs.CSWearPet()
            wp.heroGuid = heroes[i]
            wp.petGuid = batch.slots[i].guid
            u.hero = wp
            node.heros:Add(u)
        end
        list:Add(node)
    end)
    if not ok_build or not req then
        add_log("构建日渡尘影请求失败: " .. tostring(err_build))
        return false
    end

    pcall(function() store:SetCurrentLevelInfo(mode, ABYSS_TARGET_LEVEL_ID) end)

    local sent_via = nil
    local ok_req, err_req = pcall(function()
        store:ReqBattleStart(mode, ABYSS_TARGET_LEVEL_ID, req.challengeLists, nil, 0)
    end)
    if ok_req then
        sent_via = "ReqBattleStart"
    else
        add_log("ReqBattleStart 失败，尝试兜底发包: " .. tostring(err_req))
        local ok_net, err_net = pcall(function()
            local pid = CS.Protocal.ProtoID.CSProtoIDType.CSProtoAbyssChallenge
            local ch = CS.Lens.Framework.Managers.NetChannel.Main
            CS.Azur.Gameplay.Core.Net.NetManager.SendMessage(pid, req, nil, false, ch)
        end)
        if ok_net then
            sent_via = "NetManager.SendMessage"
        else
            add_log("进入日渡尘影失败: " .. tostring(err_net))
            return false
        end
    end
    local names = {}
    for i = 1, slot_count do
        names[#names + 1] = string.format("%d:%s", i, batch.slots[i].name)
    end
    add_log(string.format("已请求进入日渡尘影（塑流圜影Ⅰ, %s）：%s", sent_via, table.concat(names, " | ")))
    return true
end

local function send_retry_abyss()
    local store = get_abbys_store()
    if store then
        local ok, err = pcall(function() store:ReqAbyssChallengeRetry(nil) end)
        if ok then
            add_log("已请求深渊一键重新挑战: ReqAbyssChallengeRetry()")
            return true
        end
        add_log("ReqAbyssChallengeRetry 失败，尝试兜底发包: " .. tostring(err))
    end
    local ok2, err2 = pcall(function()
        local pid = CS.Protocal.ProtoID.CSProtoIDType.CSProtoAbyssChallengeRetry
        local msg = CS.Protocal.Cs.CSAbyssChallengeRetry()
        local ch = CS.Lens.Framework.Managers.NetChannel.Main
        CS.Azur.Gameplay.Core.Net.NetManager.SendMessage(pid, msg, nil, false, ch)
    end)
    if ok2 then
        add_log("已兜底发包: CSProtoAbyssChallengeRetry")
        return true
    end
    add_log("兜底重试发包失败: " .. tostring(err2))
    return false
end

local function send_quit_abyss(fallback)
    if not fallback then
        local store = get_abbys_store()
        if store then
            pcall(function() store:PrepareAbyssQuitUIRestoreData(false, false) end)
            local ok, err = pcall(function() store:ReqAbyssChallengeQuit(nil) end)
            if ok then
                add_log("已请求退出深渊: ReqAbyssChallengeQuit()")
                return true
            end
            add_log("ReqAbyssChallengeQuit 调用失败: " .. tostring(err))
        end
    end
    local ok2, err2 = pcall(function()
        local pid = CS.Protocal.ProtoID.CSProtoIDType.CSProtoAbyssChallengeQuit
        local msg = CS.Protocal.Cs.CSAbyssChallengeQuit()
        local ch = CS.Lens.Framework.Managers.NetChannel.Main
        CS.Azur.Gameplay.Core.Net.NetManager.SendMessage(pid, msg, nil, false, ch)
    end)
    if ok2 then
        add_log("已兜底发包退出深渊: CSProtoAbyssChallengeQuit")
        return true
    end
    add_log("兜底退出深渊失败: " .. tostring(err2))
    return false
end

local function evaluate_batch_progress(update_pre_counts)
    local pids = {}
    local seen = {}
    if state.activeBatch and state.activeBatch.slots then
        for _, sl in ipairs(state.activeBatch.slots) do
            if not seen[sl.petId] then
                seen[sl.petId] = true
                pids[#pids + 1] = sl.petId
            end
        end
    end
    refresh_pet_counts(pids)

    local gained = 0
    local any_done = false
    for _, pid in ipairs(pids) do
        local it = state.catalogMap[pid]
        if it then
            local before = state.preRunCounts[pid] or it.count
            if it.count > before then gained = gained + (it.count - before) end
            if it.isDone then any_done = true end
            if update_pre_counts then
                state.preRunCounts[pid] = it.count
            end
        end
    end
    if update_pre_counts and state.activeBatch and state.activeBatch.slots then
        for _, sl in ipairs(state.activeBatch.slots) do
            local it = state.catalogMap[sl.petId]
            if it then sl.cur = it.count end
        end
    end
    return gained, any_done
end

local dismiss_abyss_buff_popup

local function get_live_ctrl_identity(ctrl_handle, fmgr, fType)
    local live_eid = nil
    if ctrl_handle then
        live_eid = pget(function() return ctrl_handle.entity.data.entityId end)
        if live_eid == nil then
            live_eid = pget(function() return ctrl_handle.entityId end)
        end
        if live_eid == nil then
            live_eid = pget(function() return ctrl_handle.entity.data.UUID end)
        end
    end

    local live_guid = nil
    local pmgr = gget("L_PlayerManager")
    if pmgr and type(pmgr.getAllHeroCsEntity) == "function" then
        local all_heroes = pget(function() return pmgr:getAllHeroCsEntity() end)
        if type(all_heroes) == "table" then
            if live_eid ~= nil then
                local eid_str = tostring(live_eid)
                for hg, ent in pairs(all_heroes) do
                    local heid = pget(function() return ent.entity.data.entityId end)
                        or pget(function() return ent.data.entityId end)
                        or pget(function() return ent.entityId end)
                    if heid ~= nil and tostring(heid) == eid_str then
                        live_guid = hg
                        break
                    end
                end
            end
            if live_guid == nil then
                for hg, ent in pairs(all_heroes) do
                    local is_c = pget(function() return ent.isCtrl end)
                    if is_c == true then
                        live_guid = hg
                        if live_eid == nil then
                            live_eid = pget(function() return ent.entity.data.entityId end)
                                or pget(function() return ent.data.entityId end)
                                or pget(function() return ent.entityId end)
                        end
                        break
                    end
                end
            end
        end
    end

    if live_guid == nil and not state.inAbyss and fmgr then
        live_guid = pget(function() return fmgr:getControl(fType) end)
    end
    return live_guid, live_eid
end

local function hero_guid_matches(cur_ctrl, target_guid)
    if cur_ctrl == nil or target_guid == nil or target_guid == 0 then return false end
    local cur_s = tostring(cur_ctrl)
    if cur_s == tostring(target_guid) then return true end
    if state.inAbyss or state.cfg.farmMode == 1 then
        local store = get_abbys_store()
        if store then
            local snap_hg = pget(function() return store:GetDungeonSnapshotHeroGuid(target_guid) end)
            if snap_hg ~= nil and snap_hg ~= 0 and tostring(snap_hg) == cur_s then
                return true
            end
        end
    end
    return false
end

local function step_cast(in_dungeon, loading_done, ctrl_valid, ctrl_handle)
    if not in_dungeon and state.singleStep ~= "cast" then
        M.stop("释放技能时意外离开副本")
        return
    end
    local fmgr, fType, fIdx = get_formation_ctx()
    local pmgr = gget("L_PlayerManager")
    if not fmgr or not pmgr then
        M.stop("L_FormationManager 或 L_PlayerManager 不可用")
        return
    end

    local max_slots = (state.activeBatch and state.activeBatch.slots and #state.activeBatch.slots) or 3
    if state.activeSlotIdx > max_slots then
        if state.singleStep == "cast" then
            return finish_single_step(string.format("单步释放完成（确认 %d 次）", state.castConfirmedInRun))
        end
        if state.cfg.farmMode == 1 then
            set_phase("ABYSS_CHECK", "核对图鉴进度")
        else
            state.exitFallbackSent = false
            set_phase("EXIT", "退出副本")
        end
        return
    end

    local pos_data = pget(function() return fmgr:getAllPosData(fType, fIdx) end)
    local slot_entry = pos_data and pos_data[state.activeSlotIdx] or nil
    local hero_guid = nil
    if state.cfg.farmMode == 1 or state.inAbyss then
        if #state.abyssHeroGuids == 0 then
            resolve_abyss_hero_guids()
        end
        hero_guid = state.abyssHeroGuids[state.activeSlotIdx]
    end
    if not hero_guid then
        hero_guid = slot_entry and slot_entry.hero_guid or nil
    end
    local cur_ctrl, cur_eid = get_live_ctrl_identity(ctrl_handle, fmgr, fType)

    if state.cfg.farmMode == 1 or state.inAbyss then
        dismiss_abyss_buff_popup()
    end

    if state.castSubStep == "switch" then
        state.castHeroGuid = hero_guid or 0
        state.castPreSwitchCtrl = cur_ctrl
        state.castPreSwitchEntityId = cur_eid
        if hero_guid_matches(cur_ctrl, hero_guid) then
            state.castSubStep = "fire"
            state.phaseTimer = 0.0
            return
        end
        -- switchMyPlayerMainControl 恒为 0-based (0, 1, 2)；首次先用 force=false 贴合手操切人
        local idx_arg = state.activeSlotIdx - 1
        local ok = pcall(function() fmgr:switchMyPlayerMainControl(idx_arg, false, false, false) end)
        if not ok then
            add_log("切人调用失败 slot=" .. tostring(idx_arg))
        end
        state.castLastSwitchTime = 0.0
        state.castSwitchAttempts = 1
        state.castSubStep = "wait_hero"
        state.phaseTimer = 0.0
    elseif state.castSubStep == "wait_hero" then
        local matched = false
        if hero_guid_matches(cur_ctrl, hero_guid) then
            matched = true
        elseif cur_eid ~= nil and state.castPreSwitchEntityId ~= nil and tostring(cur_eid) ~= tostring(state.castPreSwitchEntityId) then
            matched = true
        elseif cur_ctrl ~= nil and state.castPreSwitchCtrl ~= nil and tostring(cur_ctrl) ~= tostring(state.castPreSwitchCtrl) then
            matched = true
        elseif state.activeSlotIdx == 1 and state.phaseTimer >= 0.35 then
            -- 槽位 1 若 0.35s 内未发生 entityId 变化，说明已在 1 号位，直接施放避免白等 3.5s
            matched = true
        end
        if matched and ctrl_valid then
            state.castSubStep = "fire"
            state.phaseTimer = 0.0
        elseif state.phaseTimer < 3.5 then
            -- 特写动画期间定期重试切人，交替 force=false / force=true
            if (state.phaseTimer - state.castLastSwitchTime) >= 0.20 then
                local use_force = (state.castSwitchAttempts % 2 == 0)
                local idx_arg = state.activeSlotIdx - 1
                pcall(function() fmgr:switchMyPlayerMainControl(idx_arg, use_force, false, false) end)
                state.castLastSwitchTime = state.phaseTimer
                state.castSwitchAttempts = state.castSwitchAttempts + 1
            end
        else
            add_log(string.format("槽位%d切人等待超时（重试%d次），继续尝试放技能",
                state.activeSlotIdx, state.castSwitchAttempts))
            state.castSubStep = "fire"
            state.phaseTimer = 0.0
        end
    elseif state.castSubStep == "fire" then
        local sk = nil
        if ctrl_handle then
            sk = pget(function() return ctrl_handle.entity.data.skillProperty:GetSkillBySlot(COMMAND_PET_ULTRA_SLOT) end)
        end
        state.castBaseCool = read_cool_time(sk) or -1.797667e9
        state.castTargetSkillId = (sk and pget(function() return sk.id end)) or 0
        local ok, err = pcall(function() pmgr:firePetSkill() end)
        if not ok then
            add_log("firePetSkill 调用失败: " .. tostring(err))
        end
        state.castRetries = 1
        state.castLastFireTime = 0.0
        state.castSubStep = "confirm"
        state.phaseTimer = 0.0
    elseif state.castSubStep == "confirm" then
        local confirmed = false
        if ctrl_handle then
            local sk = pget(function() return ctrl_handle.entity.data.skillProperty:GetSkillBySlot(COMMAND_PET_ULTRA_SLOT) end)
            if sk and state.castBaseCool <= -1e6 then
                local base_refresh = read_cool_time(sk)
                if base_refresh ~= nil and base_refresh > -1e6 then
                    state.castBaseCool = base_refresh
                end
                if state.castTargetSkillId == 0 then
                    state.castTargetSkillId = pget(function() return sk.id end) or 0
                end
            end
            local cur_cool = read_cool_time(sk)
            if cur_cool ~= nil then
                if (state.castBaseCool < -1e6 and cur_cool > -1e6) or
                   (cur_cool >= 0 and math.abs(cur_cool - state.castBaseCool) > 0.01) or
                   (cur_cool > -1e6 and cur_cool > state.castBaseCool + 0.05) then
                    confirmed = true
                end
            end
            if not confirmed then
                local sync = pget(function() return ctrl_handle.entity.data.skillSyncInfo end)
                if sync then
                    local cs = pget(function() return sync.curSkillSlot end)
                    local cid = pget(function() return sync.curSkillId end)
                    if cs == COMMAND_PET_ULTRA_SLOT or (state.castTargetSkillId ~= 0 and cid == state.castTargetSkillId) then
                        confirmed = true
                    end
                end
            end
        end
        if confirmed then
            state.castConfirmedInRun = state.castConfirmedInRun + 1
            state.castsConfirmed = state.castsConfirmed + 1
            state.castSubStep = "after"
            state.phaseTimer = 0.0
        elseif state.phaseTimer < 1.80 then
            -- 切人刚落地可能有短暂按键忽略窗口，每 0.12s 快速连发避免白等 0.70s
            if (state.phaseTimer - state.castLastFireTime) >= 0.12 then
                pcall(function() pmgr:firePetSkill() end)
                state.castLastFireTime = state.phaseTimer
                state.castRetries = state.castRetries + 1
            end
        else
            add_log(string.format("槽位%d奇波技能未检测到CD变化（已重试%d次），继续下一槽位",
                state.activeSlotIdx, state.castRetries))
            state.castSubStep = "after"
            state.phaseTimer = 0.0
        end
    elseif state.castSubStep == "after" then
        if state.phaseTimer >= state.cfg.castDelay then
            state.activeSlotIdx = state.activeSlotIdx + 1
            state.castSubStep = "switch"
            state.castRetries = 0
            state.phaseTimer = 0.0
        end
    end
end

local function step_exit(in_dungeon, loading_done, ctrl_valid)
    if not state.exitRequestSent then
        state.exitRequestSent = true
        if in_dungeon then
            send_exit_dungeon(false)
            state.phaseTimer = 0.0
        else
            set_phase("WAIT_WORLD", "已在大世界")
        end
        return
    end
    if not in_dungeon then
        set_phase("WAIT_WORLD", "等待大世界就绪并核对进度")
        return
    end
    local is_exiting = pget(function() return CS.Lens.Gameplay.Modules.Azur.AzurWorld.DungeonMgr.GetIsReqExitDungeon end) == true
    if not state.exitFallbackSent and loading_done and not is_exiting and state.phaseTimer >= 4.5 then
        state.exitFallbackSent = true
        send_exit_dungeon(true)
    elseif state.phaseTimer >= 20.0 then
        M.stop("退出副本超时")
    end
end

local function step_wait_world(in_dungeon, loading_done, ctrl_valid)
    if not in_dungeon and loading_done and ctrl_valid and state.phaseTimer >= state.cfg.exitWait then
        if state.singleStep == "exit" then
            return finish_single_step("单步退本完成！")
        end
        state.runsCompleted = state.runsCompleted + 1

        -- 核对本轮图鉴进度增长与熔断（复用 evaluate_batch_progress）
        local gained, any_done = evaluate_batch_progress(true)

        if any_done then
            state.stallCount = 0
            add_log(string.format("第%d轮完成：图鉴计数 +%d（本批已有奇波满50，切换下一批）", state.runsCompleted, gained))
            if not prepare_next_batch() then
                if M.try_auto_fill_after_farm() then return end
                M.stop("恭喜！全部可刷奇波的图鉴主动技能任务已完成！")
                return
            end
            set_phase("SWAP", "更换已完成槽位的奇波")
            return
        end

        if gained > 0 then
            state.stallCount = 0
            add_log(string.format("第%d轮完成：图鉴计数 +%d", state.runsCompleted, gained))
        else
            state.stallCount = state.stallCount + 1
            add_log(string.format("第%d轮完成：图鉴未增长（连续停滞 %d/%d）",
                state.runsCompleted, state.stallCount, state.cfg.stallLimit))
            if state.stallCount >= state.cfg.stallLimit then
                M.stop(string.format("触发熔断：连续 %d 轮图鉴进度未增长", state.stallCount))
                return
            end
        end

        -- 更新 activeBatch 显示计数
        if state.activeBatch then
            for _, sl in ipairs(state.activeBatch.slots) do
                local it = state.catalogMap[sl.petId]
                if it then sl.cur = it.count end
            end
        end
        state.enterAttemptModeIdx = 1
        state.enterModeList = build_enter_mode_list()
        set_phase("ENTER", "继续下一轮副本")
    elseif state.phaseTimer >= 25.0 then
        M.stop("等待大世界加载超时")
    end
end

--------------------------------------------------------------------------------
-- 日渡尘影（深渊 - 塑流圜影Ⅰ）状态机
--------------------------------------------------------------------------------
local ABYSS_POPUP_PAGES = { "pageAbbysBuffInfo", "pageAbbysTips" }

local function check_single_abyss_popup(pname)
    local uim = pget(function() return CS.Azur.Gameplay.UI.UIManager end)
    if uim then
        local o1 = pget(function() return uim.IsPageOpeningOrOpened(pname) end)
        if o1 == true then return true end
        local o2 = pget(function() return uim.IsPageShowed(pname) end)
        if o2 == true then return true end
    end
    local lui = gget("L_UI")
    if lui and type(lui.checkPageOpen) == "function" then
        local o3 = pget(function() return lui:checkPageOpen(pname) end)
        if o3 == true then return true end
    end
    return false
end

local function is_abyss_popup_open()
    for _, pname in ipairs(ABYSS_POPUP_PAGES) do
        if check_single_abyss_popup(pname) then
            return true, pname
        end
    end
    return false, nil
end

dismiss_abyss_buff_popup = function()
    local is_open, pname = is_abyss_popup_open()
    if not is_open then return false end
    if (state.totalClock - state.abyssLastPopupCloseTime) < 0.25 then
        return true
    end
    state.abyssLastPopupCloseTime = state.totalClock

    local uim = pget(function() return CS.Azur.Gameplay.UI.UIManager end)
    local closed_try = false
    if uim then
        local ok1 = pcall(function() uim.Close(pname, nil, nil, false) end)
        if ok1 then closed_try = true end
        if not ok1 then
            local ok2 = pcall(function() uim.Close(pname) end)
            if ok2 then closed_try = true end
        end
        local pg = pget(function() return uim.GetPage(pname) end)
        if pg then
            local ok3 = pcall(function() pg:OnEsc() end)
            if ok3 then closed_try = true end
            local ok4 = pcall(function() pg:OnClickClose() end)
            if ok4 then closed_try = true end
        end
    end
    local lui = gget("L_UI")
    if lui and type(lui.close) == "function" then
        local ok5 = pcall(function() lui:close(pname) end)
        if ok5 then closed_try = true end
    end
    if closed_try and state.abyssBuffClosedFor ~= pname then
        state.abyssBuffClosedFor = pname
        add_log("已自动关闭深渊弹窗: " .. tostring(pname))
    end
    return true
end

local function step_abyss_enter(in_abyss, loading_done, ctrl_valid)
    if in_abyss then
        set_phase("ABYSS_WAIT_READY", "已进入日渡尘影，等待加载就绪")
        return
    end
    if not state.enterRequestSent then
        state.enterRequestSent = true
        state.phaseTimer = 0.0
        state.enterSendOk = send_enter_abyss(state.activeBatch)
        if not state.enterSendOk then
            if state.singleStep == "enter" then
                return finish_single_step("单步进入日渡尘影失败")
            end
            M.stop("进入日渡尘影失败，请查看日志")
        end
        return
    end
    if state.phaseTimer >= 20.0 then
        if state.singleStep == "enter" then
            return finish_single_step("单步进入日渡尘影超时")
        end
        M.stop("进入日渡尘影超时")
    end
end

local function step_abyss_wait_ready(in_abyss, loading_done, ctrl_valid)
    local popup_open = dismiss_abyss_buff_popup()
    if in_abyss and loading_done and ctrl_valid and get_abyss_proxy_ready()
       and state.phaseTimer >= state.cfg.enterWait
       and ((not popup_open) or state.phaseTimer >= 3.5) then
        if state.singleStep == "enter" then
            return finish_single_step("单步进深渊完成")
        end
        snapshot_batch_counts()
        set_phase("ABYSS_ACTIVATE", "前往中场激活战斗")
    elseif state.phaseTimer >= 25.0 then
        M.stop("等待日渡尘影加载超时")
    end
end

local function step_abyss_activate(in_abyss, loading_done, ctrl_valid)
    if not in_abyss and state.singleStep ~= "activate" then
        M.stop("激活深渊战斗时意外离开深渊")
        return
    end
    if dismiss_abyss_buff_popup() and state.phaseTimer < 2.0 then
        return
    end
    local trig, sid, dist, canT, actName = find_abyss_combat_trigger()
    if trig == nil then
        if state.abyssTriggerGoneTime == nil then
            state.abyssTriggerGoneTime = state.phaseTimer
            add_log("已进入战斗区域，等待技能就绪")
        end
        if (state.phaseTimer - state.abyssTriggerGoneTime) >= 0.10 then
            if state.singleStep == "activate" then
                return finish_single_step("单步激活战斗完成")
            end
            -- 深渊以 node.control = heroes[1] 出生，开战后直接从槽位 1 起手施放
            state.activeSlotIdx = 1
            state.castSubStep = "fire"
            state.castRetries = 0
            state.castConfirmedInRun = 0
            set_phase("CAST", "释放 3 只奇波主动技能")
        end
        return
    end

    state.abyssTriggerGoneTime = nil
    if not state.abyssActivateLogged then
        state.abyssActivateLogged = true
        add_log(string.format("检测到开战区域 sid=%s dist=%s canTrigger=%s action=%s",
            tostring(sid), dist and string.format("%.2f", dist) or "?", tostring(canT), tostring(actName)))
    end

    -- 直接通过原生 TriggerInteractEvt(Enter) 激活开战区域（实测无后闪避且即时生效）
    if not state.abyssFallbackEnterSent then
        state.abyssFallbackEnterSent = true
        local ok, err = pcall(function()
            local reason = CS.Azur.Gameplay.World.WorldInteract.WorldInteractActionInvoker.InteractReason.Enter
            trig:TriggerInteractEvt(reason)
        end)
        add_log(string.format("触发开战区域(Enter, dist=%s): %s",
            dist and string.format("%.2f", dist) or "?", ok and "ok" or tostring(err)))
        return
    end

    if state.phaseTimer >= 0.80 and not state.abyssFallbackClickSent then
        state.abyssFallbackClickSent = true
        local ok, err = pcall(function()
            local reason = CS.Azur.Gameplay.World.WorldInteract.WorldInteractActionInvoker.InteractReason.BtnClick
            trig:TriggerInteractEvt(reason)
        end)
        add_log(string.format("兜底触发开战区域(BtnClick, dist=%s): %s",
            dist and string.format("%.2f", dist) or "?", ok and "ok" or tostring(err)))
    elseif state.phaseTimer >= 1.80 and not state.abyssRetryEnterSent then
        state.abyssRetryEnterSent = true
        local ok, err = pcall(function()
            local reason = CS.Azur.Gameplay.World.WorldInteract.WorldInteractActionInvoker.InteractReason.Enter
            trig:TriggerInteractEvt(reason)
        end)
        add_log(string.format("重试触发开战区域(Enter, dist=%s): %s",
            dist and string.format("%.2f", dist) or "?", ok and "ok" or tostring(err)))
    elseif state.phaseTimer >= 9.0 then
        if state.singleStep == "activate" then
            return finish_single_step("单步激活战斗超时（未触发开战区域）")
        end
        M.stop("激活深渊战斗超时（未触发开战区域）")
    end
end

local function step_abyss_check(in_abyss)
    if state.phaseTimer < 0.25 then return end
    local gained, any_done = evaluate_batch_progress(false)
    if any_done then
        evaluate_batch_progress(true)
        state.runsCompleted = state.runsCompleted + 1
        state.stallCount = 0
        state.abyssPendingCheck = false
        add_log(string.format("深渊第%d轮完成：图鉴计数 +%d（本批已有奇波满50，退出换下一批）", state.runsCompleted, gained))
        set_phase("ABYSS_QUIT", "本批奇波已完成，退出深渊换下一批")
        return
    end
    if gained > 0 then
        evaluate_batch_progress(true)
        state.runsCompleted = state.runsCompleted + 1
        state.stallCount = 0
        state.abyssPendingCheck = false
        add_log(string.format("深渊第%d轮完成：图鉴计数 +%d", state.runsCompleted, gained))
        set_phase("ABYSS_RETRY", "同批奇波继续：一键重新挑战")
    elseif state.phaseTimer >= 1.20 then
        -- 计数同步可能滞后，延迟到重开就绪后再复核一次（保留 preRunCounts）
        state.abyssPendingCheck = true
        set_phase("ABYSS_RETRY", "等待重开后复核图鉴进度")
    end
end

local function step_abyss_retry(in_abyss, loading_done, ctrl_valid)
    if not in_abyss then
        set_phase("ABYSS_WAIT_WORLD", "已离开深渊")
        return
    end
    if not state.abyssRetrySent then
        state.abyssRetrySent = true
        state.abyssRetryPrePos = get_player_pos_xyz()
        if not send_retry_abyss() then
            if state.singleStep == "retry" then
                return finish_single_step("单步重新挑战失败")
            end
            M.stop("深渊重新挑战发包失败")
            return
        end
        set_phase("ABYSS_WAIT_RETRY", "等待深渊重新挑战加载完成")
    end
end

local function step_abyss_wait_retry(in_abyss, loading_done, ctrl_valid)
    dismiss_abyss_buff_popup()
    local trig = find_abyss_combat_trigger()
    if not state.abyssRetrySawReset then
        if (not loading_done) or (not ctrl_valid) or (not in_abyss) then
            state.abyssRetrySawReset = true
        elseif state.phaseTimer >= 0.45 then
            if trig ~= nil then
                state.abyssRetrySawReset = true
            else
                local curPos = get_player_pos_xyz()
                local moved = obj_dist_xyz(curPos, state.abyssRetryPrePos)
                if moved and moved >= 3.0 then
                    state.abyssRetrySawReset = true
                end
            end
        end
    end

    local min_wait = (trig ~= nil) and math.min(0.40, state.cfg.enterWait) or math.max(0.60, state.cfg.enterWait)
    if state.abyssRetrySawReset and in_abyss and loading_done and ctrl_valid
       and get_abyss_proxy_ready() and state.phaseTimer >= min_wait
       and (trig ~= nil or state.phaseTimer >= 2.2) then
        if state.singleStep == "retry" then
            return finish_single_step("单步重新挑战完成")
        end
        if state.abyssPendingCheck then
            local gained, any_done = evaluate_batch_progress(true)
            state.abyssPendingCheck = false
            state.runsCompleted = state.runsCompleted + 1
            if any_done then
                state.stallCount = 0
                add_log(string.format("深渊第%d轮完成（重开后核对）：图鉴计数 +%d（本批已有奇波满50，退出换下一批）", state.runsCompleted, gained))
                set_phase("ABYSS_QUIT", "本批奇波已完成，退出深渊换下一批")
                return
            elseif gained > 0 then
                state.stallCount = 0
                add_log(string.format("深渊第%d轮完成（重开后核对）：图鉴计数 +%d", state.runsCompleted, gained))
            else
                state.stallCount = state.stallCount + 1
                add_log(string.format("深渊第%d轮未增长（连续停滞 %d/%d）",
                    state.runsCompleted, state.stallCount, state.cfg.stallLimit))
                if state.stallCount >= state.cfg.stallLimit then
                    M.stop(string.format("触发熔断：连续 %d 轮图鉴进度未增长", state.stallCount))
                    return
                end
            end
        else
            snapshot_batch_counts()
            local _, any_done = evaluate_batch_progress(false)
            if any_done then
                state.stallCount = 0
                add_log("检测到本批奇波已满50，退出深渊换下一批")
                set_phase("ABYSS_QUIT", "本批奇波已完成，退出深渊换下一批")
                return
            end
        end
        set_phase("ABYSS_ACTIVATE", "前往中场激活战斗")
    elseif state.phaseTimer >= 25.0 then
        M.stop("等待深渊重新挑战超时")
    end
end

local function step_abyss_quit(in_abyss, loading_done, ctrl_valid)
    if not state.exitRequestSent then
        state.exitRequestSent = true
        if in_abyss then
            send_quit_abyss(false)
            state.phaseTimer = 0.0
        else
            set_phase("ABYSS_WAIT_WORLD", "已在大世界")
        end
        return
    end
    if not in_abyss then
        set_phase("ABYSS_WAIT_WORLD", "等待大世界就绪并切换下一批")
        return
    end
    if not state.exitFallbackSent and loading_done and state.phaseTimer >= 4.5 then
        state.exitFallbackSent = true
        send_quit_abyss(true)
    elseif state.phaseTimer >= 20.0 then
        M.stop("退出深渊超时")
    end
end

local function step_abyss_wait_world(in_abyss, loading_done, ctrl_valid)
    if not in_abyss and loading_done and ctrl_valid and state.phaseTimer >= state.cfg.exitWait then
        if state.singleStep == "exit" then
            return finish_single_step("单步退出深渊完成")
        end
        if not prepare_next_batch() then
            if M.try_auto_fill_after_farm() then return end
            M.stop("恭喜！全部可刷奇波的图鉴主动技能任务已完成！")
            return
        end
        snapshot_batch_counts()
        set_phase("ABYSS_ENTER", "进入日渡尘影（塑流圜影Ⅰ）")
    elseif state.phaseTimer >= 25.0 then
        M.stop("等待大世界加载超时")
    end
end

--------------------------------------------------------------------------------
-- 公开接口
--------------------------------------------------------------------------------
-- 自动进化：用游戏自己的 playEvolutionTimeline(guid) 把可进化到缺口目标的奇波升阶
-- playEvolutionTimeline 会打开 pagePetEvo 结算页；不点“继续”就会一直停在那里
-- 这里等它出现后直接请求关闭，再继续原有的 5 秒重扫
local function close_evo_result_page()
    local pname = "pagePetEvo"
    local uim = pget(function() return CS.Azur.Gameplay.UI.UIManager end)
    if uim then
        local opening = pget(function() return uim.IsPageOpeningOrOpened(pname) end)
        local showed = pget(function() return uim.IsPageShowed(pname) end)
        if opening == true or showed == true then
            local ok = pcall(function() uim.Close(pname, nil, nil, true) end)
            if ok then
                add_log("检测到进化结算页 pagePetEvo，已请求自动关闭")
                return true
            end
        end
    end
    local lui = gget("L_UI")
    if lui and type(lui.checkPageOpen) == "function" then
        if pget(function() return lui:checkPageOpen(pname) end) == true then
            if type(lui.close) == "function" then
                pcall(function() lui:close(pname) end)
                add_log("检测到进化结算页 pagePetEvo（L_UI），已请求自动关闭")
                return true
            end
        end
    end
    return false
end

function M.evolve_missing_step()
    local ps = gget("L_PetStore")
    if not ps or type(ps.playEvolutionTimeline) ~= "function" then
        add_log("自动进化停止：playEvolutionTimeline 接口不可用")
        state.evoAuto = false
        state.evoRescanAt = nil
        return "no_api"
    end
    if type(state.catalogList) ~= "table" or #state.catalogList == 0 then
        M.scan(true)
    end
    state.evoTried = state.evoTried or {}
    local target, guid = nil, nil
    for _, it in ipairs(state.catalogList) do
        if not it.isDone and it.noHouse and it.evoCount and it.evoCount > 0 then
            for _, g in ipairs(it.evoGuids or {}) do
                if not state.evoTried[g] then target = it; guid = g; break end
            end
            if guid then break end
        end
    end
    if not target or not guid then
        state.evoAuto = false
        state.evoRescanAt = nil
        add_log("自动进化结束：没有可补且可直接进化的缺口了")
        return "done"
    end
    state.evoTried[guid] = true
    local ok, err = pcall(function() return ps:playEvolutionTimeline(guid) end)
    if not ok then
        add_log("自动进化请求失败：" .. tostring(err))
        state.evoAuto = false
        state.evoRescanAt = nil
        return "error"
    end
    state.evoAuto = true
    state.evoRescanAt = (os and os.time and os.time() or 0) + 5
    state.evoPageCheckAt = state.totalClock + 1.0
    state.evoPageCheckTries = 0
    add_log(string.format("已请求进化 → %s（%s）；5秒后自动重扫", target.name, tostring(target.petId)))
    return "sent"
end

function M.evolve_missing_start()
    if state.running then return "running" end
    state.evoAuto = true
    state.evoTried = {}
    state.evoRescanAt = nil
    return M.evolve_missing_step()
end

-- 自动孵化：getHomeBuildProductDataList 只返回已占用的条目
-- 满位时三个桩各 4 条；清空后该桩 list 变 0 条所以空位 = 4 - #list
-- 只从背包里 hatch_state==0（未排队、未孵化）且未锁定的蛋里，选池子含缺口目标的
local kHatchSlotsPerHouse = 4
local function hatch_free_slot(ps, hs)
    local okall, all = pcall(function() return hs:getAllCsHomeBuildData() end)
    if not okall or type(all) ~= "table" then return nil, 0 end
    local first, free = nil, 0
    for _, b in pairs(all) do
        local tp = pget(function() return hs:getHomeBuildingType(b) end)
        if tp == 12 then
            local list = pget(function() return hs:getHomeBuildProductDataList(b) end)
            if type(list) == "table" then
                local empty = kHatchSlotsPerHouse - #list
                if empty > 0 then
                    free = free + empty
                    if not first then first = { bld = tonumber(b.guid), guid = tonumber(b.guid) } end
                end
            end
        end
    end
    return first and first.bld, free
end

function M.hatch_missing_step()
    local ps = gget("L_PetStore")
    local hs = gget("L_HomeStore")
    if not ps or not hs then
        add_log("自动孵化停止：L_PetStore 或 L_HomeStore 不可用")
        state.hatchAuto = false
        state.hatchRescanAt = nil
        return "no_api"
    end
    if type(state.catalogList) ~= "table" or #state.catalogList == 0 then M.scan(true) end
    local bld, freeSlots = hatch_free_slot(ps, hs)
    if state.hatchPending then
        -- 放蛋请求到 UI 列表更新有延迟：等槽位占用增加后才允许下一发，避免以为还有空位连发
        if freeSlots < (state.hatchLastFree or freeSlots) then
            state.hatchPending = false
            state.hatchPendingChecks = 0
        else
            state.hatchPendingChecks = (state.hatchPendingChecks or 0) + 1
            if state.hatchPendingChecks >= 3 then
                state.hatchPending = false
                state.hatchPendingChecks = 0
                state.hatchAuto = false
                state.hatchRescanAt = nil
                add_log("自动孵化暂停：发出请求后槽位占用没有变化，避免重复放蛋")
                return "no-change"
            end
            state.hatchRescanAt = (os and os.time and os.time() or 0) + 5
            return "waiting"
        end
    end
    if not bld or freeSlots <= 0 then
        if not state.hatchFullNotified then
            add_log("孵化队列已满：三个孵化桩没有空位；每30秒自动重查，有空位再放蛋（不发请求）")
            state.hatchFullNotified = true
        end
        state.hatchAuto = true
        state.hatchRescanAt = (os and os.time and os.time() or 0) + 30
        return "full"
    end
    state.hatchFullNotified = false
    state.hatchTried = state.hatchTried or {}
    local target, chosen
    for _, it in ipairs(state.catalogList) do
        if not it.isDone and it.noHouse and (it.eggIdleCount or 0) > 0 then
            for _, eg in ipairs(it.eggGuids or {}) do
                if eg and eg.guid and not state.hatchTried[eg.guid] then target = it; chosen = eg; break end
            end
            if chosen then break end
        end
    end
    if not chosen then
        state.hatchAuto = false
        state.hatchRescanAt = nil
        add_log("自动孵化结束：没有可用的缺口蛋了（余蛋已在队列或没有对应蛋）")
        return "none"
    end
    state.hatchTried[chosen.guid] = true
    local ok, ret = pcall(function() return ps:req_hatchPetEgg(bld, chosen.guid, nil) end)
    if not ok then
        add_log("自动孵化请求失败：" .. tostring(ret))
        state.hatchAuto = false
        state.hatchRescanAt = nil
        return "error"
    end
    add_log(string.format("req_hatchPetEgg(%s, %s) -> %s", tostring(bld), tostring(chosen.guid), tostring(ret)))
    state.hatchAuto = true
    state.hatchRescanAt = (os and os.time and os.time() or 0) + 5
    state.hatchPending = true
    state.hatchPendingChecks = 0
    state.hatchLastFree = freeSlots
    add_log(string.format("已把蛋 %s 放入孵化桩 %s（目标：%s）；5秒后自动重扫", tostring(chosen.configId), tostring(bld), target.name))
    return "sent"
end

function M.hatch_missing_start()
    if state.running then return "running" end
    state.hatchAuto = true
    state.hatchTried = {}
    state.hatchRescanAt = nil
    state.hatchFullNotified = false
    state.hatchPending = false
    state.hatchPendingChecks = 0
    state.hatchLastFree = nil
    return M.hatch_missing_step()
end

-- ===== 「开始自动挂机」后的自动补齐：捕捉 / 进化 / 孵化 =====
local function auto_fill_missing_count()
    local count = 0
    for _, it in ipairs(state.catalogList) do
        if not it.isDone and it.noHouse then count = count + 1 end
    end
    return count
end

-- 主循环没有可排班批次时调用：还有无小屋的未完成图鉴就转入 AUTO_FILL 阶段；
-- 没有缺口返回 false，让调用方按原流程停止
function M.try_auto_fill_after_farm()
    if not state.autoFill then return false end
    if type(state.catalogList) ~= "table" or #state.catalogList == 0 then
        if not M.scan(true) then return false end
    end
    local missing = auto_fill_missing_count()
    if missing <= 0 then return false end
    state.running = true
    state.autoFillCaptureWanted = false
    state.autoFillCaptureTried = false
    state.autoFillEvoTried = state.evoAuto == true
    state.autoFillNextAt = state.totalClock
    set_phase("AUTO_FILL", string.format("自动补齐缺口（缺 %d 种）", missing))
    add_log(string.format("自动挂机：可刷批次已清空，发现 %d 种无小屋奇波，开始自动补齐", missing))
    return true
end

-- C++ 的自动抓缺口循环停下时回调这里（无新可抓点 / 20 次无目标 / 扫描失败）
function M.on_auto_capture_done(reason)
    if not state.autoFill then return end
    state.autoFillCaptureWanted = false
    state.autoFillCaptureTried = true
    state.autoFillNextAt = state.totalClock
    add_log("自动挂机：自动抓缺口结束，检查是否获得可刷奇波")
end

-- 自动抓缺口收尾：把扫描后出现的可进化缺口交给已有自动流程
-- 孵化不再自动接上（用户要求只提示手孵）
function M.capture_followup()
    if state.running then return "running" end
    if type(state.catalogList) ~= "table" or #state.catalogList == 0 then
        if not M.scan(true) then return "scan_failed" end
    end
    local evo = 0
    for _, it in ipairs(state.catalogList) do
        if not it.isDone and it.noHouse and (it.evoCount or 0) > 0 then evo = evo + 1 end
    end
    if state.cfg.autoEvolve and evo > 0 and not state.evoAuto then
        M.evolve_missing_start()
        add_log("自动抓缺口收尾：已自动接上进化的缺口")
        return "started:进化"
    end
    return "idle"
end

function M.set_config(cfg)
    if type(cfg) ~= "table" then return end
    if type(cfg.farmMode) == "number" then
        local new_mode = (math.floor(cfg.farmMode) == 1) and 1 or 0
        if new_mode ~= state.cfg.farmMode then
            if state.running then
                M.stop("切换刷取方案，已自动停止")
            end
            state.cfg.farmMode = new_mode
            state.singleStep = nil
            state.abyssHeroGuids = {}
            state.abyssPendingCheck = false
            state.workingEnterMode = 0
            state.enterRequestSent = false
            state.exitRequestSent = false
            state.exitFallbackSent = false
            state.swapSubStep = "check"
            state.swapRetries = 0
            state.castRetries = 0
            state.castSubStep = "switch"
            state.lastError = ""
        end
    end
    if type(cfg.dungeonKeyword) == "string" then state.cfg.dungeonKeyword = cfg.dungeonKeyword end
    if type(cfg.dungeonIdOverride) == "number" then state.cfg.dungeonIdOverride = math.floor(cfg.dungeonIdOverride) end
    if type(cfg.enterMode) == "number" then state.cfg.enterMode = math.floor(cfg.enterMode) end
    if type(cfg.excludeWorking) == "boolean" then state.cfg.excludeWorking = cfg.excludeWorking end
    if type(cfg.allowDuplicateSpecies) == "boolean" then state.cfg.allowDuplicateSpecies = cfg.allowDuplicateSpecies end
    if type(cfg.swapDelay) == "number" then state.cfg.swapDelay = math.max(0.05, cfg.swapDelay) end
    if type(cfg.enterWait) == "number" then state.cfg.enterWait = math.max(0.10, cfg.enterWait) end
    if type(cfg.castDelay) == "number" then state.cfg.castDelay = math.max(0.02, cfg.castDelay) end
    if type(cfg.exitWait) == "number" then state.cfg.exitWait = math.max(0.20, cfg.exitWait) end
    if type(cfg.stallLimit) == "number" then state.cfg.stallLimit = math.max(1, math.floor(cfg.stallLimit)) end
    if type(cfg.autoEvolve) == "boolean" then state.cfg.autoEvolve = cfg.autoEvolve end
    if type(cfg.autoCapture) == "boolean" then state.cfg.autoCapture = cfg.autoCapture end
    if #state.catalogList > 0 then
        build_workflow_from_list()
    end
end

function M.start()
    if state.running then return "already_running" end
    local ret_code = "started"
    local ok_start, err_start = xpcall(function()
        query_scene_status()
        state.singleStep = nil
        state.swapSubStep = "check"
        state.swapRetries = 0
        state.exitRequestSent = false
        state.exitFallbackSent = false
        state.abyssPendingCheck = false
        state.lastError = ""

        if not M.scan(false) then
            ret_code = "scan_failed"
            return
        end
        state.autoFill = true
        state.autoFillCaptureWanted = false
        state.autoFillNextAt = state.totalClock
        state.completionHints = ""
        if state.cfg.farmMode == 1 then
            if not check_abyss_unlocked() then
                add_log("无法启动：日渡尘影（塑流圜影Ⅰ）尚未解锁，请先推进主线或切换日常委托方案")
                ret_code = "abyss_locked"
                return
            end
            state.abyssUnlocked = true
            if not prepare_next_batch() then
                if M.try_auto_fill_after_farm() then
                    ret_code = "started"
                    return
                end
                state.autoFill = false
                add_log("没有可自动刷的奇波（均已满 50 或无闲置奇波）")
                ret_code = "no_work"
                return
            end
            state.running = true
            state.stallCount = 0
            if state.inAbyss then
                set_phase("ABYSS_QUIT", "已在深渊内，先退出再按新批次进入")
                add_log("启动日渡尘影自动挂机：检测到当前已在深渊内，先退出重置编队")
            else
                snapshot_batch_counts()
                set_phase("ABYSS_ENTER", "进入日渡尘影（塑流圜影Ⅰ）")
                add_log("启动日渡尘影自动挂机：目标关卡 塑流圜影Ⅰ (levelId=10001, dungeonId=34760)")
            end
            ret_code = "started"
            return
        end

        state.abyssHeroGuids = {}
        if state.inAbyss then
            state.lastError = "当前仍在深渊内，请先退出深渊再启动日常委托挂机"
            add_log(state.lastError)
            ret_code = "in_abyss"
            return
        end
        if get_target_dungeon_id() <= 0 then
            M.search_dungeons(state.cfg.dungeonKeyword, false)
        end
        if get_target_dungeon_id() <= 0 then
            add_log("无法启动：未找到目标副本 ID，请搜索或手动填写 dungeonId")
            ret_code = "no_dungeon"
            return
        end
        if not prepare_next_batch() then
            if M.try_auto_fill_after_farm() then
                ret_code = "started"
                return
            end
            state.autoFill = false
            add_log("没有可自动刷的奇波（均已满 50 或无闲置奇波）")
            ret_code = "no_work"
            return
        end
        state.running = true
        state.stallCount = 0
        if state.inDungeon then
            set_phase("EXIT", "当前在副本内，先退回大世界再换宠")
            add_log("启动自动挂机：检测到当前在副本内，先退回大世界")
        else
            set_phase("SWAP", "开始换宠")
            add_log(string.format("启动自动挂机：目标副本 %d (%s)", get_target_dungeon_id(), state.resolvedDungeonName))
        end
        ret_code = "started"
    end, function(e)
        return tostring(e) .. " | " .. (debug and debug.traceback and debug.traceback("", 2) or "")
    end)
    if not ok_start then
        state.running = false
        state.lastError = "启动异常: " .. tostring(err_start)
        add_log(state.lastError)
        return "error"
    end
    if ret_code == "started" then
        if state.cfg.autoEvolve and not state.evoAuto then  -- opt-in only; default off
            state.evoAuto = true
            state.evoTried = {}
            state.evoRescanAt = nil
            M.evolve_missing_step()
        end
    end
    return ret_code
end

function M.stop(reason)
    state.running = false
    state.singleStep = nil
    state.autoFill = false
    state.autoFillCaptureWanted = false
    state.autoFillCaptureTried = false
    state.autoFillEvoTried = false
    state.autoFillNextAt = 0.0
    -- Stopping must also stop the evolution/hatch helpers: tick() drives them before the
    -- running check, so leaving these set would keep them going after stop/unload.
    state.evoAuto = false
    state.evoRescanAt = nil
    state.evoPageCheckAt = nil
    state.evoPageCheckTries = 0
    state.evoTried = {}
    state.hatchAuto = false
    state.hatchRescanAt = nil
    state.hatchPending = false
    state.hatchPendingChecks = 0
    set_phase("IDLE", reason or "已停止")
    add_log("停止：" .. (reason or "用户手动停止"))
    return "stopped"
end

function M.step_swap_first()
    if state.running then return "busy" end
    if not M.scan(false) then return "scan_failed" end
    if not prepare_next_batch() then
        add_log("无可用排班批次")
        return "no_work"
    end
    state.running = true
    state.singleStep = "swap"
    set_phase("SWAP", "单步换宠中")
    return "ok"
end

function M.step_enter()
    if state.running then return "busy" end
    if state.cfg.farmMode == 1 then
        if not state.activeBatch then
            if not M.scan(false) then return "scan_failed" end
            if not prepare_next_batch() then
                add_log("无可用排班批次")
                return "no_work"
            end
        end
        if not check_abyss_unlocked() then
            add_log("日渡尘影（塑流圜影Ⅰ）尚未解锁")
            return "abyss_locked"
        end
        state.running = true
        state.singleStep = "enter"
        set_phase("ABYSS_ENTER", "单步进入日渡尘影中")
        return "ok"
    end
    if get_target_dungeon_id() <= 0 then
        M.search_dungeons(state.cfg.dungeonKeyword, false)
    end
    if get_target_dungeon_id() <= 0 then
        add_log("未找到目标副本 ID")
        return "no_dungeon"
    end
    state.running = true
    state.singleStep = "enter"
    state.enterAttemptModeIdx = 1
    state.enterModeList = build_enter_mode_list()
    set_phase("ENTER", "单步进本中")
    return "ok"
end

function M.step_abyss_activate()
    if state.running then return "busy" end
    state.running = true
    state.singleStep = "activate"
    set_phase("ABYSS_ACTIVATE", "单步激活深渊战斗中")
    return "ok"
end

function M.step_abyss_retry()
    if state.running then return "busy" end
    state.running = true
    state.singleStep = "retry"
    set_phase("ABYSS_RETRY", "单步重新挑战深渊中")
    return "ok"
end

function M.step_cast()
    if state.running then return "busy" end
    state.running = true
    state.singleStep = "cast"
    state.activeSlotIdx = 1
    state.castSubStep = "switch"
    state.castRetries = 0
    state.castConfirmedInRun = 0
    set_phase("CAST", "单步放技能中")
    return "ok"
end

function M.step_exit()
    if state.running then return "busy" end
    state.running = true
    state.singleStep = "exit"
    state.exitFallbackSent = false
    if state.cfg.farmMode == 1 or state.inAbyss then
        set_phase("ABYSS_QUIT", "单步退出深渊中")
    else
        set_phase("EXIT", "单步退本中")
    end
    return "ok"
end

local function step_auto_fill(dt)
    if state.autoFillCaptureWanted then return end
    if state.totalClock < (state.autoFillNextAt or 0) then return end
    state.autoFillNextAt = state.totalClock + 1.0

    if not M.scan(true) then
        state.autoFillNextAt = state.totalClock + 3.0
        return
    end
    if #state.workflow > 0 then
        state.running = false
        local r = M.start()
        if r == "started" then
            add_log("自动挂机：已补齐奇波，继续自动刷技能")
            return
        end
        state.running = true
        set_phase("AUTO_FILL", string.format("补齐后重新启动失败：%s", tostring(r)))
        state.autoFillNextAt = state.totalClock + 3.0
        return
    end

    local missing = auto_fill_missing_count()
    if missing <= 0 then
        state.autoFill = false
        state.running = false
        state.completionHints = "自动挂机完成：全部图鉴的奇波主动技能任务已完成，没有待办"
        M.stop("恭喜！全部图鉴的奇波主动技能任务已完成！")
        return
    end

    -- 能进化优先进化；进化没有可用的了，再去尝试大世界捕捉；最后才是手孵提示
    if state.evoAuto then
        state.autoFillEvoTried = true
        return
    end
    if not state.autoFillEvoTried and (state.summary.evoCanFillCount or 0) > 0 then
        state.autoFillEvoTried = true
        state.evoAuto = true
        state.evoTried = {}
        state.evoRescanAt = nil
        state.evoPageCheckAt = nil
        state.evoPageCheckTries = 0
        add_log(string.format("自动挂机：%d 种缺口可进化，开始自动进化", state.summary.evoCanFillCount))
        M.evolve_missing_step()
        state.autoFillNextAt = state.totalClock + 1.0
        return
    end

    if not state.autoFillCaptureTried then
        if state.cfg.autoCapture and (state.summary.noPathCount or 0) > 0 then
            state.autoFillCaptureTried = true
            state.autoFillCaptureWanted = true
            state.autoFillNextAt = state.totalClock + 2.0
            set_phase("AUTO_FILL", "自动抓缺口")
            add_log(string.format("自动挂机：%d 种无小屋缺口可尝试捕捉，开始自动抓缺口", state.summary.noPathCount))
            return
        end
        state.autoFillCaptureTried = true
    end

    -- 自动挂机真正结束后才生成待办（只在「日志」页展示，不在扫描后常驻工作流页）
    local finish_lines = { string.format("自动挂机完成：仍有 %d 种无小屋图鉴未补齐", missing) }
    local gift_names = {}
    for _, it in ipairs(state.catalogList) do
        if not it.isDone and it.noHouse and it.giftOnly then gift_names[#gift_names + 1] = it.name end
    end
    if #gift_names > 0 then
        finish_lines[#finish_lines + 1] = ""
        finish_lines[#finish_lines + 1] = "【好感度 / 剧情任务】"
        finish_lines[#finish_lines + 1] = table.concat(gift_names, "、")
    end
    if (state.hatchHintCount or 0) > 0 then
        finish_lines[#finish_lines + 1] = ""
        finish_lines[#finish_lines + 1] = "【可按蛋孵化（能捕捉的仍优先捕捉、能进化的优先进化）】"
        finish_lines[#finish_lines + 1] = state.hatchHints or ""
    end
    state.completionHints = table.concat(finish_lines, "\n")
    add_log("自动挂机完成：还剩 " .. tostring(missing) .. " 种无小屋图鉴未补齐，待办清单见「日志」页")
    state.autoFill = false
    state.running = false
    local stop_msg = string.format("自动挂机结束：已尝试可补齐的缺口，仍有 %d 种奇波暂无获取途径", missing)
    local gift_missing = state.summary.giftOnlyCount or 0
    if gift_missing > 0 then
        stop_msg = stop_msg .. string.format("（其中 %d 种是 A/B 后缀的好感度/剧情赠送）", gift_missing)
    end
    local boss_missing = state.summary.specialBossCount or 0
    if boss_missing > 0 then
        stop_msg = stop_msg .. string.format("（其中 %d 种是每周可星结1次的特殊Boss，也可孵蛋）", boss_missing)
    end
    local periodic_missing = state.summary.periodicBossCount or 0
    if periodic_missing > 0 then
        stop_msg = stop_msg .. string.format("（其中 %d 种是每周一/周四刷新的周期Boss，也可孵蛋）", periodic_missing)
    end
    M.stop(stop_msg)
end

function M.tick(dt)
    dt = tonumber(dt) or 0.016
    if dt < 0 then dt = 0 elseif dt > 0.5 then dt = 0.5 end
    state.totalClock = state.totalClock + dt

    if state.evoPageCheckAt and state.totalClock >= state.evoPageCheckAt then
        state.evoPageCheckAt = nil
        if close_evo_result_page() then
            state.evoPageCheckTries = 0
        else
            state.evoPageCheckTries = (state.evoPageCheckTries or 0) + 1
            if state.evoPageCheckTries < 30 then
                state.evoPageCheckAt = state.totalClock + 0.5
            end
        end
    end
    if state.evoAuto and state.evoRescanAt and os.time() >= state.evoRescanAt then
        state.evoRescanAt = nil
        if M.scan(true) then
            M.evolve_missing_step()
        else
            state.evoAuto = false
            add_log("自动进化后重扫失败：" .. tostring(state.lastError))
        end
    end
    if state.hatchAuto and state.hatchRescanAt and os.time() >= state.hatchRescanAt then
        state.hatchRescanAt = nil
        if M.scan(true) then
            M.hatch_missing_step()
        else
            state.hatchAuto = false
            add_log("自动孵化后重扫失败：" .. tostring(state.lastError))
        end
    end
    if not state.running then
        state.pollTimer = state.pollTimer + dt
        if state.pollTimer >= 0.5 then
            state.pollTimer = 0.0
            query_scene_status()
            state.abyssUnlocked = check_abyss_unlocked()
        end
        return "idle"
    end

    state.phaseTimer = state.phaseTimer + dt
    local in_dungeon, loading_done, ctrl_valid, ctrl_handle, _, in_abyss = query_scene_status()
    local in_scene = (state.cfg.farmMode == 1 or in_abyss) and in_abyss or in_dungeon

    local ok, err = xpcall(function()
        if state.phase == "AUTO_FILL" then
            step_auto_fill(dt)
        elseif state.phase == "SWAP" then
            step_swap(dt)
        elseif state.phase == "ENTER" then
            step_enter(in_dungeon, loading_done, ctrl_valid)
        elseif state.phase == "WAIT_IN_DUNGEON" then
            step_wait_in_dungeon(in_dungeon, loading_done, ctrl_valid)
        elseif state.phase == "CAST" then
            step_cast(in_scene, loading_done, ctrl_valid, ctrl_handle)
        elseif state.phase == "EXIT" then
            step_exit(in_dungeon, loading_done, ctrl_valid)
        elseif state.phase == "WAIT_WORLD" then
            step_wait_world(in_dungeon, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_ENTER" then
            step_abyss_enter(in_abyss, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_WAIT_READY" then
            step_abyss_wait_ready(in_abyss, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_ACTIVATE" then
            step_abyss_activate(in_abyss, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_CHECK" then
            step_abyss_check(in_abyss)
        elseif state.phase == "ABYSS_RETRY" then
            step_abyss_retry(in_abyss, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_WAIT_RETRY" then
            step_abyss_wait_retry(in_abyss, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_QUIT" then
            step_abyss_quit(in_abyss, loading_done, ctrl_valid)
        elseif state.phase == "ABYSS_WAIT_WORLD" then
            step_abyss_wait_world(in_abyss, loading_done, ctrl_valid)
        end
    end, function(e)
        return tostring(e) .. " | " .. (debug and debug.traceback and debug.traceback("", 2) or "")
    end)

    if not ok then
        state.lastError = tostring(err)
        M.stop("状态机异常: " .. state.lastError)
    end
    return state.phase
end

function M.get_snapshot_json()
    local batch_desc = ""
    if state.activeBatch and state.activeBatch.slots then
        local parts = {}
        for i, sl in ipairs(state.activeBatch.slots) do
            local it = state.catalogMap[sl.petId]
            local cur = it and it.count or sl.cur
            parts[#parts + 1] = string.format("%d:%s %d/%d", i, sl.name, cur, sl.target)
        end
        batch_desc = table.concat(parts, " | ")
    end
    return json_encode({
        running = state.running,
        phase = state.phase,
        phaseDetail = state.phaseDetail,
        inDungeon = state.inDungeon,
        inAbyss = state.inAbyss,
        abyssUnlocked = state.abyssUnlocked,
        farmMode = state.cfg.farmMode,
        loadingDone = state.loadingDone,
        ctrlValid = state.ctrlValid,
        runsCompleted = state.runsCompleted,
        castsConfirmed = state.castsConfirmed,
        stallCount = state.stallCount,
        resolvedDungeonId = state.resolvedDungeonId,
        resolvedDungeonName = state.resolvedDungeonName,
        resolvedDungeonKind = state.resolvedDungeonKind,
        resolvedEnterMode = state.resolvedEnterMode,
        dungeonDiag = state.dungeonDiag,
        activeBatchDesc = batch_desc,
        autoFill = state.autoFill,
        autoCaptureWanted = state.autoFillCaptureWanted,
        hatchHintCount = state.hatchHintCount or 0,
        hatchHints = state.hatchHints or "",
        completionHints = state.completionHints or "",
        giftOnlyCount = state.summary.giftOnlyCount or 0,
        specialBossCount = state.summary.specialBossCount or 0,
        periodicBossCount = state.summary.periodicBossCount or 0,
        lastError = state.lastError,
        catalogTotal = state.summary.catalogTotal,
        doneCount = state.summary.doneCount,
        todoCount = state.summary.todoCount,
        missingCount = state.summary.missingCount,
        noHouseCount = state.summary.noHouseCount,
        eggCanFillCount = state.summary.eggCanFillCount,
        eggReadyCount = state.summary.eggReadyCount,
        evoCanFillCount = state.summary.evoCanFillCount,
        noPathCount = state.summary.noPathCount,
        eggOnlyCount = state.summary.eggOnlyCount,
        totalBatches = state.summary.totalBatches,
        totalRuns = state.summary.totalRuns,
        totalPets = state.summary.totalPets,
        idlePets = state.summary.idlePets,
        workingPets = state.summary.workingPets,
    })
end

function M.get_workflow_tsv()
    local lines = {}
    for _, b in ipairs(state.workflow) do
        local s1 = b.slots[1] and (b.slots[1].name .. "(" .. b.slots[1].simRem .. ")") or "-"
        local s2 = b.slots[2] and (b.slots[2].name .. "(" .. b.slots[2].simRem .. ")") or "-"
        local s3 = b.slots[3] and (b.slots[3].name .. "(" .. b.slots[3].simRem .. ")") or "-"
        lines[#lines + 1] = string.format("%d\t%s\t%s\t%s\t%d", b.index, safe_str(s1), safe_str(s2), safe_str(s3), b.runs)
    end
    return table.concat(lines, "\n")
end

-- view_mode: 0=待刷, 1=缺闲置, 2=已完成, 3=全部
function M.get_catalog_tsv(view_mode, filter_kw)
    view_mode = tonumber(view_mode) or 0
    filter_kw = lower_str(trim(filter_kw or ""))
    local lines = {}
    for _, item in ipairs(state.catalogList) do
        local ok = true
        if view_mode == 0 then ok = (not item.isDone and item.idleCount > 0)
        elseif view_mode == 1 then ok = (not item.isDone and item.idleCount == 0)
        elseif view_mode == 2 then ok = item.isDone
        elseif view_mode == 4 then ok = (not item.isDone and item.noHouse == true)
        end
        if ok and filter_kw ~= "" then
            local nm = lower_str(item.name)
            local id_s = tostring(item.petId)
            if not string.find(nm, filter_kw, 1, true) and not string.find(id_s, filter_kw, 1, true) then
                ok = false
            end
        end
        if ok then
            local acq = "-"
            if item.noHouse then
                if item.giftOnly then acq = "好感度/剧情赠送"
                elseif item.specialBoss then acq = "特殊Boss（每周星结1次，也可孵蛋）"
                elseif item.periodicBoss then acq = "周期Boss（每周一/周四刷新，也可孵蛋）"
                elseif item.acq == "evo" or item.acq == "evo+egg" then acq = "可进化"
                elseif item.worldCapture then acq = item.eggSource and "可捕捉，也可孵" or "可捕捉"
                elseif item.hatchOnly then acq = "只能孵化(需手孵)"
                elseif item.eggCount > 0 then acq = "蛋可补"
                else acq = "无获取途径" end
            end
            local no_path = (item.noHouse and not item.isDone and item.worldCapture and not item.giftOnly and not item.specialBoss and not item.periodicBoss) and 1 or 0
            lines[#lines + 1] = string.format("%s\t%d\t%d/%d\t%d\t%d\t%d\t%s\t%d",
                safe_str(item.name), item.petId, item.count, item.target,
                item.remaining, item.idleCount, item.workingCount, acq, no_path)
            if #lines >= 300 then break end
        end
    end
    return table.concat(lines, "\n")
end

function M.get_logs_text()
    return table.concat(state.logs, "\n")
end

function M.get_dungeon_diag()
    return state.dungeonDiag or ""
end

add_log("KiboSkillAuto Lua 模块已加载")
rawset(_G, "KiboSkillAuto", M)
return "installed"
