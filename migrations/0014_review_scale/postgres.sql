-- ============================================================================
-- 0014_review_scale -- POSTGRES PORT: same shape as sqlite3.sql, using
-- in-place ALTERs + partial indexes. Counters are maintained by the C/TS
-- writers on this dialect (no triggers in this schema family).
-- ============================================================================

-- ---------------------------------------------------------------------------
-- 1. product_reviews: thread metadata, flags, counters, keyset indexes.
-- ---------------------------------------------------------------------------
ALTER TABLE product_reviews
    ADD COLUMN root_id TEXT NULL REFERENCES product_reviews(id) ON DELETE SET NULL,
    ADD COLUMN depth INT NOT NULL DEFAULT 0,
    ADD COLUMN flags INT NOT NULL DEFAULT 0,
    ADD COLUMN like_count INT NOT NULL DEFAULT 0,
    ADD COLUMN reply_count INT NOT NULL DEFAULT 0;

UPDATE product_reviews SET root_id = NULL, depth = 0 WHERE parent_id IS NULL;
UPDATE product_reviews r
SET root_id = CASE WHEN p.parent_id IS NULL THEN p.id ELSE p.parent_id END,
    depth = CASE WHEN p.parent_id IS NULL THEN 1 ELSE 2 END
FROM product_reviews p
WHERE p.id = r.parent_id;

ALTER TABLE product_reviews ADD CONSTRAINT chk_product_reviews_thread CHECK (
    (parent_id IS NULL AND root_id IS NULL AND depth = 0)
    OR (parent_id IS NOT NULL AND root_id IS NOT NULL
        AND depth >= 1 AND depth <= 5)
);

CREATE UNIQUE INDEX uq_product_reviews_root_user
    ON product_reviews(product_id, user_id)
    WHERE parent_id IS NULL AND deleted_at IS NULL;

CREATE INDEX idx_product_reviews_product_feed
    ON product_reviews(product_id, created_at DESC, id DESC)
    WHERE deleted_at IS NULL;
CREATE INDEX idx_product_reviews_parent_feed
    ON product_reviews(parent_id, created_at ASC, id ASC)
    WHERE deleted_at IS NULL;
CREATE INDEX idx_product_reviews_user_feed
    ON product_reviews(user_id, created_at DESC, id DESC)
    WHERE deleted_at IS NULL;
CREATE INDEX idx_product_reviews_rating
    ON product_reviews(product_id, rating)
    WHERE deleted_at IS NULL AND rating IS NOT NULL;

UPDATE product_reviews r
SET like_count = x.c
FROM (SELECT review_id, COUNT(*) c FROM review_likes GROUP BY review_id) x
WHERE x.review_id = r.id;
UPDATE product_reviews r
SET reply_count = x.c
FROM (SELECT parent_id, COUNT(*) c FROM product_reviews
      WHERE parent_id IS NOT NULL AND deleted_at IS NULL
      GROUP BY parent_id) x
WHERE x.parent_id = r.id;

CREATE INDEX idx_review_likes_user ON review_likes(user_id, created_at);

-- ---------------------------------------------------------------------------
-- 2. Per-product counters + star histogram.
-- ---------------------------------------------------------------------------
ALTER TABLE products
    ADD COLUMN review_count INT NOT NULL DEFAULT 0,
    ADD COLUMN rating_count INT NOT NULL DEFAULT 0,
    ADD COLUMN rating_sum INT NOT NULL DEFAULT 0,
    ADD COLUMN comment_count INT NOT NULL DEFAULT 0;

CREATE TABLE IF NOT EXISTS product_review_stars (
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE CASCADE,
    rating INT NOT NULL CHECK (rating >= 1 AND rating <= 5),
    count INT NOT NULL DEFAULT 0,
    PRIMARY KEY (product_id, rating)
);

INSERT INTO product_review_stars (product_id, rating, count)
SELECT product_id, rating, COUNT(*)
FROM product_reviews
WHERE parent_id IS NULL AND rating IS NOT NULL AND deleted_at IS NULL
GROUP BY product_id, rating
ON CONFLICT DO NOTHING;

UPDATE products p
SET review_count = COALESCE(s.review_count, 0),
    rating_count = COALESCE(s.rating_count, 0),
    rating_sum = COALESCE(s.rating_sum, 0),
    comment_count = COALESCE(s.comment_count, 0)
FROM (
    SELECT product_id,
           SUM(CASE WHEN parent_id IS NULL THEN 1 ELSE 0 END) AS review_count,
           SUM(CASE WHEN parent_id IS NULL AND rating IS NOT NULL
                    THEN 1 ELSE 0 END) AS rating_count,
           COALESCE(SUM(CASE WHEN parent_id IS NULL THEN rating ELSE 0 END), 0)
               AS rating_sum,
           COUNT(*) AS comment_count
    FROM product_reviews
    WHERE deleted_at IS NULL
    GROUP BY product_id
) s
WHERE s.product_id = p.id;

-- ---------------------------------------------------------------------------
-- 3. Typed interaction kinds + flags + edge rows.
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS interaction_kind_dicts (
    id INT PRIMARY KEY,
    label TEXT NOT NULL,
    sort_order INT NOT NULL DEFAULT 0
);

INSERT INTO interaction_kind_dicts (id, label, sort_order) VALUES
    (0, 'Review',     0),
    (1, 'Like',       1),
    (2, 'Comment',    2),
    (3, 'Cart touch', 3),
    (4, 'View',       4),
    (5, 'Share',      5),
    (6, 'Purchase',   6),
    (7, 'Custom',     7)
ON CONFLICT DO NOTHING;

ALTER TABLE customer_interactions
    ADD COLUMN kind INT,
    ADD COLUMN flags INT NOT NULL DEFAULT 0;

UPDATE customer_interactions SET kind = CASE
    WHEN UPPER(COALESCE(interaction_type, '')) = 'REVIEW'     THEN 0
    WHEN UPPER(COALESCE(interaction_type, '')) = 'LIKE'       THEN 1
    WHEN UPPER(COALESCE(interaction_type, '')) = 'COMMENT'    THEN 2
    WHEN UPPER(COALESCE(interaction_type, '')) = 'CART_TOUCH' THEN 3
    WHEN UPPER(COALESCE(interaction_type, '')) = 'VIEW'       THEN 4
    WHEN UPPER(COALESCE(interaction_type, '')) = 'SHARE'      THEN 5
    WHEN UPPER(COALESCE(interaction_type, '')) = 'PURCHASE'   THEN 6
    ELSE 7
END;

ALTER TABLE customer_interactions
    ALTER COLUMN kind SET NOT NULL,
    ALTER COLUMN kind SET DEFAULT 0;
ALTER TABLE customer_interactions DROP COLUMN interaction_type;

CREATE INDEX idx_customer_interactions_customer
    ON customer_interactions(customer_id, created_at DESC, id DESC);
CREATE INDEX idx_customer_interactions_user
    ON customer_interactions(user_id, created_at DESC, id DESC);
CREATE INDEX idx_customer_interactions_kind
    ON customer_interactions(kind, created_at DESC, id DESC);

CREATE TABLE IF NOT EXISTS customer_interaction_kinds (
    interaction_id TEXT NOT NULL
        REFERENCES customer_interactions(id) ON DELETE CASCADE,
    kind INT NOT NULL
        REFERENCES interaction_kind_dicts(id) ON DELETE RESTRICT,
    PRIMARY KEY (interaction_id, kind)
);

INSERT INTO customer_interaction_kinds (interaction_id, kind)
SELECT id, kind FROM customer_interactions
ON CONFLICT DO NOTHING;
