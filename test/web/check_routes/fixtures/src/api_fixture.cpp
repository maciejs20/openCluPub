// Fixture of check_routes.py: one route of each finding kind and the accepted patterns.

// Guarded at once.
esp_err_t handle_ok(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  return ESP_OK;
}

// Delegates to a guarded helper.
esp_err_t guarded(httpd_req_t *req, int action)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  return ESP_OK;
}

// Delegating handler.
esp_err_t handle_delegate(httpd_req_t *req)
{
  return guarded(req, 1);
}

// No guard: a finding.
esp_err_t handle_open(httpd_req_t *req)
{
  // require_auth(req) only in a comment does not count
  return ESP_OK;
}

// Read route.
esp_err_t handle_get(httpd_req_t *req)
{
  return ESP_OK;
}

// Everyday route documented without login (CSRF check only).
esp_err_t handle_wake(httpd_req_t *req)
{
  if (!require_everyday(req))
  {
    return ESP_OK;
  }
  return ESP_OK;
}

// Registers the fixture routes of every finding kind.
void register_fixture()
{
  static const httpd_uri_t routes[] = {
      {"/api/ok", HTTP_POST, handle_ok, nullptr},
      {"/api/delegate", HTTP_PUT, handle_delegate, nullptr},
      {"/api/open", HTTP_POST, handle_open, nullptr},
      {"/api/unlisted", HTTP_POST, handle_ok, nullptr},
      {"/api/unlocked", HTTP_DELETE, handle_ok, nullptr},
      {"/api/read", HTTP_GET, handle_get, nullptr},
      {"/api/screen/wake", HTTP_POST, handle_wake, nullptr},
      {"/*", HTTP_GET, handle_get, nullptr},
  };
}
