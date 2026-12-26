-- Geo admin hierarchy (isolated geo database only).
-- Applied by schema_apply_and_upgrade_scoped(SCHEMA_SCOPE_GEO).

-- ============================================================================
-- 2. GEO ADMIN AREAS
-- ============================================================================

CREATE TABLE IF NOT EXISTS provinces (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    prov_id @KEY(32) NOT NULL UNIQUE,
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS districts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    dist_id @KEY(32) NOT NULL UNIQUE,
    province_id @ID NOT NULL @REF(provinces(id)),
    type TEXT NOT NULL,
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS communes (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    comm_id @KEY(32) NOT NULL,
    district_id @ID NOT NULL @REF(districts(id)),
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS villages (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    vill_id @KEY(32) NOT NULL,
    commune_id @ID NOT NULL @REF(communes(id)),
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    is_not_active TEXT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE VIEW IF NOT EXISTS v_geo_hierarchy AS
SELECT
    v.id AS id,
    v.vill_id AS village_code,
    v.name_kh AS village_name,
    c.name_kh AS commune_name,
    d.name_kh AS district_name,
    p.name_kh AS province_name,
    v.deleted_at AS deleted_at,
    v.created_at AS created_at
FROM villages v
JOIN communes c ON v.commune_id = c.id
JOIN districts d ON c.district_id = d.id
JOIN provinces p ON d.province_id = p.id;

