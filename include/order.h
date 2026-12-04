#ifndef ORDER_H
#define ORDER_H

#include <string>
#include <cstdint>
#include "types.h"

class Order {
public:
    Order(int64_t order_id, std::string symbol, Side side,
          Price price, Quantity quantity, int64_t timestamp,
          OrderType order_type = OrderType::LIMIT);

    // Getters
    int64_t     getOrderId()   const { return order_id_; }
    std::string getSymbol()    const { return symbol_; }
    Side        getSide()      const { return side_; }
    Price       getPrice()     const { return price_; }
    Quantity    getQuantity()  const { return quantity_; }
    Quantity    getFilled()    const { return filled_; }
    int64_t     getTimestamp() const { return timestamp_; }
    OrderType   getOrderType() const { return order_type_; }

    // State
    Quantity getRemaining() const { return quantity_ - filled_; }
    bool     isFilled()     const { return filled_ >= quantity_; }

    // Actions
    void fill(Quantity qty);

    // In-place quantity modification (preserves time priority).
    // Sets quantity_ = new_qty. Returns false if new_qty <= filled_ (already consumed).
    bool resize(Quantity new_qty);

    // Display
    void print() const;

private:
    int64_t     order_id_;
    std::string symbol_;
    Side        side_;
    Price       price_;
    Quantity    quantity_;
    Quantity    filled_;
    int64_t     timestamp_;
    OrderType   order_type_;
};

#endif // ORDER_H