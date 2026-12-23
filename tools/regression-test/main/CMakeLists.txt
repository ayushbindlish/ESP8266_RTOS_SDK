idf_component_register(SRCS "main.c" "test_timers.c" "test_pins.c" "test_spi.c" "test_i2c.c" "test_system.c" "test_net.c" "test_tls.c" "test_wifi.c" "test_cxx.cpp"
                       INCLUDE_DIRS "."
                       PRIV_INCLUDE_DIRS "../../../components/esp_http_client/lib/include"
                                         "../../../components/mdns/private_include"
                       EMBED_TXTFILES "certs/ca.pem" "certs/other_ca.pem" "certs/server.pem" "certs/server.key" "certs/isrg_root_x1.pem")
