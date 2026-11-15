# Fixture of check_routes.py

| Metoda | Ścieżka | Opis |
|---|---|---|
| POST 🔒 | `/api/ok` | guarded |
| POST 🔒 | `/api/open` | documented, but the handler has no guard |
| DELETE | `/api/unlocked` | not marked 🔒 |
| GET | `/api/read?id=<n>` | read with a query |
| POST | `/api/screen/wake` | open by decision |

### `PUT /api/delegate` 🔒
