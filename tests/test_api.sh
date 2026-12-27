#!/usr/bin/env bash
set -euo pipefail

BASE_URL="${BASE_URL:-http://localhost:8080}"
API="${BASE_URL}/api/v1.1"
PASS=0
FAIL=0

req() {
  local method="$1"
  local url="$2"
  local token="${3:-}"
  local body="${4:-}"
  local args=(-sS -X "$method" -w "\n%{http_code}")
  if [[ -n "$token" ]]; then
    args+=(-H "Authorization: Bearer ${token}")
  fi
  if [[ -n "$body" ]]; then
    args+=(-H "Content-Type: application/json" -d "$body")
  fi
  curl "${args[@]}" "$url"
}

assert_status() {
  local label="$1"
  local expected="$2"
  local resp="$3"
  local code
  code="$(printf '%s' "$resp" | tail -n1)"
  if [[ "$code" == "$expected" ]]; then
    echo "[PASS] ${label} (HTTP ${code})"
    PASS=$((PASS + 1))
  else
    local body
    body="$(printf '%s' "$resp" | sed '$d')"
    echo "[FAIL] ${label}: expected HTTP ${expected}, got HTTP ${code}; body=${body}"
    FAIL=$((FAIL + 1))
  fi
}

assert_py() {
  local label="$1"
  local resp="$2"
  local expr="$3"
  local body
  body="$(printf '%s' "$resp" | sed '$d')"
  if python3 -c "import json, sys; d = json.loads(sys.argv[1]); assert (${expr}), d" "$body" 2>/dev/null; then
    echo "[PASS] ${label}"
    PASS=$((PASS + 1))
  else
    echo "[FAIL] ${label}: assertion failed on body=${body}"
    FAIL=$((FAIL + 1))
  fi
}

json_field() {
  local resp="$1"
  local field="$2"
  local body
  body="$(printf '%s' "$resp" | sed '$d')"
  python3 -c "import json, sys; print(json.loads(sys.argv[1])[sys.argv[2]])" "$body" "$field"
}

echo "=== 1. Healthcheck & public routes ==="
R="$(req GET "${BASE_URL}/health")"
assert_status "GET /health" 200 "$R"
assert_py "health status == ok" "$R" "d['status'] == 'ok'"

R="$(req GET "${API}/counters")"
assert_status "GET /counters" 200 "$R"

R="$(req GET "${API}/history?limit=5")"
assert_status "GET /history" 200 "$R"

echo "=== 2. Guest RBAC (401 without token) ==="
assert_status "Guest GET /auth/profile -> 401" 401 "$(req GET "${API}/auth/profile")"
assert_status "Guest GET /auth/users -> 401" 401 "$(req GET "${API}/auth/users")"
assert_status "Guest DELETE /auth/users -> 401" 401 "$(req DELETE "${API}/auth/users" "" '{"username":"user1"}')"
assert_status "Guest GET /admin/stats -> 401" 401 "$(req GET "${API}/admin/stats")"
assert_status "Guest GET /admin/run-tests -> 401" 401 "$(req GET "${API}/admin/run-tests")"
assert_status "Guest POST /works/calc-individual -> 401" 401 "$(req POST "${API}/works/calc-individual" "" '{"data":[1,2],"desired_range":1}')"
assert_status "Guest GET /works/history-individual -> 401" 401 "$(req GET "${API}/works/history-individual")"

echo "=== 3. Auth, SQLi, Login ==="
R="$(req POST "${API}/auth/login" "" '{"username":"'"'"' OR 1=1 --","password":"x"}')"
assert_status "SQLi login blocked -> 401" 401 "$R"

TEST_USER="e2e_user_$(date +%s)"
BODY_REG="{\"username\":\"${TEST_USER}\",\"password\":\"pass1234\"}"
R="$(req POST "${API}/auth/register" "" "$BODY_REG")"
assert_status "Register new user -> 201" 201 "$R"

R="$(req POST "${API}/auth/register" "" "$BODY_REG")"
assert_status "Duplicate register -> 409" 409 "$R"

R_USER="$(req POST "${API}/auth/login" "" '{"username":"user1","password":"user1"}')"
assert_status "Login user1 -> 200" 200 "$R_USER"
USER_TOKEN="$(json_field "$R_USER" token)"

R_ADMIN="$(req POST "${API}/auth/login" "" '{"username":"admin1","password":"admin1"}')"
assert_status "Login admin1 -> 200" 200 "$R_ADMIN"
ADMIN_TOKEN="$(json_field "$R_ADMIN" token)"

R_OWNER="$(req POST "${API}/auth/login" "" '{"username":"owner1","password":"owner1"}')"
assert_status "Login owner1 -> 200" 200 "$R_OWNER"
OWNER_TOKEN="$(json_field "$R_OWNER" token)"

R_TMP="$(req POST "${API}/auth/login" "" "$BODY_REG")"
assert_status "Login temp user -> 200" 200 "$R_TMP"
TMP_TOKEN="$(json_field "$R_TMP" token)"

R="$(req GET "${API}/auth/profile" "$USER_TOKEN")"
assert_status "GET /auth/profile (user1)" 200 "$R"
assert_py "profile ttl_seconds_left > 0 and <= 300" "$R" "0 < d['ttl_seconds_left'] <= 300"

R="$(req POST "${API}/auth/refresh" "$USER_TOKEN")"
assert_status "POST /auth/refresh (user1)" 200 "$R"

echo "=== 4. RBAC matrix (user / admin / owner) ==="
assert_status "user1 GET /auth/users -> 403" 403 "$(req GET "${API}/auth/users" "$USER_TOKEN")"
assert_status "user1 GET /admin/stats -> 403" 403 "$(req GET "${API}/admin/stats" "$USER_TOKEN")"
assert_status "user1 GET /admin/run-tests -> 403" 403 "$(req GET "${API}/admin/run-tests" "$USER_TOKEN")"
BODY_DEL_TMP="{\"username\":\"${TEST_USER}\"}"
BODY_PWD_TMP="{\"username\":\"${TEST_USER}\",\"new_password\":\"newpass123\"}"
assert_status "user1 DELETE /auth/users -> 403" 403 "$(req DELETE "${API}/auth/users" "$USER_TOKEN" "$BODY_DEL_TMP")"
assert_status "user1 PUT other password -> 403" 403 "$(req PUT "${API}/auth/users/password" "$USER_TOKEN" '{"username":"admin1","new_password":"hacked"}')"

assert_status "admin1 GET /auth/users -> 200" 200 "$(req GET "${API}/auth/users" "$ADMIN_TOKEN")"
R_RBAC_OWN="$(req PUT "${API}/auth/users/password" "$ADMIN_TOKEN" '{"username":"owner1","new_password":"hacked"}')"
assert_status "admin1 PUT owner1 password -> 403" 403 "$R_RBAC_OWN"
assert_py "admin1 PUT owner1 returns explicit RBAC message" "$R_RBAC_OWN" "'Admin can change password' in d['error']"
assert_status "admin1 PUT nonexistent password -> 404" 404 "$(req PUT "${API}/auth/users/password" "$ADMIN_TOKEN" '{"username":"no_such_user_xyz","new_password":"pass1234"}')"
assert_status "admin1 PUT user password -> 200" 200 "$(req PUT "${API}/auth/users/password" "$ADMIN_TOKEN" "$BODY_PWD_TMP")"
assert_status "admin1 DELETE owner1 -> 403" 403 "$(req DELETE "${API}/auth/users" "$ADMIN_TOKEN" '{"username":"owner1"}')"
assert_status "owner1 DELETE owner1 -> 403" 403 "$(req DELETE "${API}/auth/users" "$OWNER_TOKEN" '{"username":"owner1"}')"
assert_status "admin1 DELETE nonexistent -> 404" 404 "$(req DELETE "${API}/auth/users" "$ADMIN_TOKEN" '{"username":"no_such_user_xyz"}')"
assert_status "admin1 DELETE temp user -> 200" 200 "$(req DELETE "${API}/auth/users" "$ADMIN_TOKEN" "$BODY_DEL_TMP")"
assert_status "Deleted user token invalidated -> 401" 401 "$(req GET "${API}/auth/profile" "$TMP_TOKEN")"

R_LOGS="$(req GET "${API}/admin/stats" "$ADMIN_TOKEN")"
assert_status "admin1 GET /admin/stats -> 200" 200 "$R_LOGS"
assert_py "logs have non-empty datetime" "$R_LOGS" "len(d) > 0 and len(d[0]['datetime']) == 19"

echo "=== 5. Individual module: Extremum Search ==="
R="$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[12,-7,45,3.5,45],"desired_range":20}')"
assert_status "POST calc-individual PDF control (range=20)" 200 "$R"
assert_py "PDF control result matches manual calc" "$R" \
  "d['count']==5 and d['max_value']==45 and d['max_index']==3 and d['min_value']==-7 and d['min_index']==2 and d['range']==52 and d['limit']==13 and d['already_satisfied'] is False and d['change_count']==2 and len(d['adjustments'])==2 and d['adjustments'][0]['index']==3 and d['adjustments'][0]['decrease_by']==32 and d['adjustments'][1]['index']==5 and d['adjustments'][1]['decrease_by']==32"

R="$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[12,-7,45,3.5,45],"desired_range":100}')"
assert_status "POST calc-individual PDF set 3 (range=100)" 200 "$R"
assert_py "PDF set 3 already_satisfied == True" "$R" \
  "d['limit']==93 and d['already_satisfied'] is True and d['change_count']==0 and d['adjustments']==[]"

R="$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[7],"desired_range":0}')"
assert_status "POST calc-individual boundary n=1" 200 "$R"
assert_py "Boundary n=1 values" "$R" \
  "d['count']==1 and d['max_value']==7 and d['min_value']==7 and d['range']==0 and d['already_satisfied'] is True"

R_ERR_EMPTY="$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[],"desired_range":10}')"
assert_status "Invalid empty array -> 400" 400 "$R_ERR_EMPTY"
assert_py "Empty array error message preserved" "$R_ERR_EMPTY" "'at least 1' in d['error']"

R_ERR_NEG="$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[1,2,3],"desired_range":-5}')"
assert_status "Invalid negative desired_range -> 400" 400 "$R_ERR_NEG"
assert_py "Negative desired_range error message preserved" "$R_ERR_NEG" "'desired_range must be >= 0' in d['error']"

assert_status "Incomplete JSON missing desired_range -> 400" 400 "$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[1,2,3]}')"
assert_status "Incomplete JSON missing data -> 400" 400 "$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"desired_range":10}')"
assert_status "Invalid non-numeric element -> 400" 400 "$(req POST "${API}/works/calc-individual" "$USER_TOKEN" '{"data":[1,"abc",3],"desired_range":10}')"

R_HIST="$(req GET "${API}/works/history-individual?limit=5" "$USER_TOKEN")"
assert_status "GET /works/history-individual -> 200" 200 "$R_HIST"
assert_py "history-individual contains saved calculations" "$R_HIST" "len(d) >= 3"

echo "=== 6. Built-in 40 autotests (20 system + 20 individual) ==="
R_TESTS="$(req GET "${API}/admin/run-tests" "$ADMIN_TOKEN")"
assert_status "GET /admin/run-tests -> 200" 200 "$R_TESTS"
assert_py "All 40 built-in tests PASSED (20 system + 20 individual)" "$R_TESTS" \
  "d['status']=='success' and d['total_tests']==40 and d['passed']==40 and d['failed']==0 and d['system_tests_passed']==20 and d['individual_tests_passed']==20"

echo "=== 7. Logout ==="
assert_status "POST /auth/logout (user1)" 200 "$(req POST "${API}/auth/logout" "$USER_TOKEN")"
assert_status "Logged-out token rejected -> 401" 401 "$(req GET "${API}/auth/profile" "$USER_TOKEN")"

echo "============================================="
echo "E2E SUMMARY: PASSED=${PASS}, FAILED=${FAIL}"
echo "============================================="
[[ "$FAIL" -eq 0 ]]
