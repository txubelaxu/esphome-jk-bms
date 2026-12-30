"""Read only page in the ESP32 with all the BMSs, the cells and the recorded incidents."""

import gzip
from pathlib import Path

import esphome.codegen as cg
from esphome.components import web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PORT
from esphome.core import CORE

from ..jk_rs485_sniffer import CONF_JK_RS485_SNIFFER_ID, JkRS485Sniffer

CODEOWNERS = ["@txubelaxu"]
DEPENDENCIES = ["network", "jk_rs485_sniffer"]
AUTO_LOAD = ["web_server_base"]

CONF_PAGE_ID = "page_id"

jk_rs485_web_ns = cg.esphome_ns.namespace("jk_rs485_web")
JkRS485Web = jk_rs485_web_ns.class_("JkRS485Web", cg.Component)


def _clients(config):
    # One browser with the page open, and another one
    if hasattr(web_server_base, "add_httpd_clients"):
        web_server_base.add_httpd_clients(3, "jk_rs485_web")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(JkRS485Web),
            cv.GenerateID(CONF_PAGE_ID): cv.declare_id(cg.uint8),
            cv.GenerateID(CONF_JK_RS485_SNIFFER_ID): cv.use_id(JkRS485Sniffer),
            cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
            # The same server as web_server, which has its own port option
            cv.Optional(CONF_PORT): cv.port,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    _clients,
)


async def to_code(config):
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    parent = await cg.get_variable(config[CONF_JK_RS485_SNIFFER_ID])
    var = cg.new_Pvariable(config[CONF_ID], base, parent)
    await cg.register_component(var, config)
    if CONF_PORT in config and "web_server" not in CORE.config:
        cg.add(base.set_port(config[CONF_PORT]))
    page = gzip.compress(Path(__file__).with_name("panel.html").read_bytes(), 9, mtime=0)
    data = cg.progmem_array(config[CONF_PAGE_ID], list(page))
    cg.add(var.set_page(data, len(page)))
