/**
  ******************************************************************************
  * @file    bacnet_def.h
  * @brief   BACnet numbers used by this controller (ASHRAE 135, the enumerations
  *          of clause 21). Only the values this firmware needs are listed.
  ******************************************************************************
  */
#ifndef __BACNET_DEF_H
#define __BACNET_DEF_H

/* ---- object types (BACnetObjectType) ---- */
#define OBJ_ANALOG_INPUT            0u
#define OBJ_ANALOG_OUTPUT           1u
#define OBJ_ANALOG_VALUE            2u
#define OBJ_BINARY_INPUT            3u
#define OBJ_BINARY_OUTPUT           4u
#define OBJ_BINARY_VALUE            5u
#define OBJ_DEVICE                  8u

#define BACNET_MAX_INSTANCE         4194303u    /* 2^22 - 1; as a device instance = "any device" */
#define BACNET_ARRAY_ALL            0xFFFFFFFFu /* no array index given */

/* ---- property identifiers (BACnetPropertyIdentifier) ---- */
#define PROP_ACTIVE_TEXT            4u
#define PROP_ALL                    8u
#define PROP_APDU_TIMEOUT           11u
#define PROP_APPLICATION_SOFTWARE_VERSION 12u
#define PROP_DESCRIPTION            28u
#define PROP_DEVICE_ADDRESS_BINDING 30u
#define PROP_EVENT_STATE            36u
#define PROP_FIRMWARE_REVISION      44u
#define PROP_INACTIVE_TEXT          46u
#define PROP_LOCATION               58u
#define PROP_MAX_APDU_LENGTH_ACCEPTED 62u
#define PROP_MODEL_NAME             70u
#define PROP_NUMBER_OF_APDU_RETRIES 73u
#define PROP_OBJECT_IDENTIFIER      75u
#define PROP_OBJECT_LIST            76u
#define PROP_OBJECT_NAME            77u
#define PROP_OBJECT_TYPE            79u
#define PROP_OPTIONAL               80u
#define PROP_OUT_OF_SERVICE         81u
#define PROP_POLARITY               84u
#define PROP_PRESENT_VALUE          85u
#define PROP_PRIORITY_ARRAY         87u
#define PROP_PROTOCOL_OBJECT_TYPES_SUPPORTED 96u
#define PROP_PROTOCOL_SERVICES_SUPPORTED 97u
#define PROP_PROTOCOL_VERSION       98u
#define PROP_RELIABILITY            103u
#define PROP_RELINQUISH_DEFAULT     104u
#define PROP_REQUIRED               105u
#define PROP_SEGMENTATION_SUPPORTED 107u
#define PROP_STATUS_FLAGS           111u
#define PROP_SYSTEM_STATUS          112u
#define PROP_UNITS                  117u
#define PROP_VENDOR_IDENTIFIER      120u
#define PROP_VENDOR_NAME            121u
#define PROP_PROTOCOL_REVISION      139u
#define PROP_DATABASE_REVISION      155u
#define PROP_PROPERTY_LIST          371u
#define PROP_CURRENT_COMMAND_PRIORITY 431u

/* ---- engineering units (BACnetEngineeringUnits) ---- */
#define UNITS_MILLIAMPERES          2u
#define UNITS_VOLTS                 5u
#define UNITS_DEGREES_CELSIUS       62u
#define UNITS_NO_UNITS              95u
#define UNITS_PERCENT               98u

/* ---- other enumerations ---- */
#define SEGMENTATION_NONE           3u
#define SYSTEM_STATUS_OPERATIONAL   0u
#define EVENT_STATE_NORMAL          0u
#define RELIABILITY_NO_FAULT        0u
#define POLARITY_NORMAL             0u
#define POLARITY_REVERSE            1u
#define BINARY_INACTIVE             0u
#define BINARY_ACTIVE               1u
#define REINIT_COLDSTART            0u
#define REINIT_WARMSTART            1u

/* ---- confirmed services (BACnetConfirmedServiceChoice) ---- */
#define SERVICE_READ_PROPERTY           12u
#define SERVICE_READ_PROPERTY_MULTIPLE  14u
#define SERVICE_WRITE_PROPERTY          15u
#define SERVICE_REINITIALIZE_DEVICE     20u

/* ---- unconfirmed services (BACnetUnconfirmedServiceChoice) ---- */
#define SERVICE_I_AM                    0u
#define SERVICE_I_HAVE                  1u
#define SERVICE_WHO_HAS                 7u
#define SERVICE_WHO_IS                  8u

/* ---- Protocol_Services_Supported bit numbers (BACnetServicesSupported) ---- */
#define SS_READ_PROPERTY            12u
#define SS_READ_PROPERTY_MULTIPLE   14u
#define SS_WRITE_PROPERTY           15u
#define SS_REINITIALIZE_DEVICE      20u
#define SS_I_AM                     26u
#define SS_I_HAVE                   27u
#define SS_WHO_HAS                  33u
#define SS_WHO_IS                   34u
#define SS_BIT_COUNT                41u     /* services defined at protocol revision 14 */
#define OTS_BIT_COUNT               55u     /* object types defined at protocol revision 14 */

/* ---- APDU types (upper nibble of the first APDU byte) ---- */
#define PDU_CONFIRMED_REQUEST       0x00u
#define PDU_UNCONFIRMED_REQUEST     0x10u
#define PDU_SIMPLE_ACK              0x20u
#define PDU_COMPLEX_ACK             0x30u
#define PDU_ERROR                   0x50u
#define PDU_REJECT                  0x60u
#define PDU_ABORT                   0x70u

/* ---- error class / code (BACnetErrorClass, BACnetErrorCode) ---- */
#define ERR_CLASS_DEVICE            0u
#define ERR_CLASS_OBJECT            1u
#define ERR_CLASS_PROPERTY          2u
#define ERR_CLASS_RESOURCES         3u
#define ERR_CLASS_SECURITY          4u
#define ERR_CLASS_SERVICES          5u

#define ERR_CODE_OTHER                  0u
#define ERR_CODE_INVALID_DATA_TYPE      9u
#define ERR_CODE_PASSWORD_FAILURE       26u
#define ERR_CODE_SERVICE_REQUEST_DENIED 29u
#define ERR_CODE_UNKNOWN_OBJECT         31u
#define ERR_CODE_UNKNOWN_PROPERTY       32u
#define ERR_CODE_VALUE_OUT_OF_RANGE     37u
#define ERR_CODE_WRITE_ACCESS_DENIED    40u
#define ERR_CODE_INVALID_ARRAY_INDEX    42u
#define ERR_CODE_PROPERTY_IS_NOT_AN_ARRAY 50u

/* ---- reject / abort reasons ---- */
#define REJECT_OTHER                    0u
#define REJECT_INVALID_TAG              4u
#define REJECT_MISSING_REQUIRED_PARAMETER 5u
#define REJECT_UNRECOGNIZED_SERVICE     9u

#define ABORT_OTHER                     0u
#define ABORT_SEGMENTATION_NOT_SUPPORTED 4u

/* ---- application tag numbers ---- */
#define TAG_NULL                    0u
#define TAG_BOOLEAN                 1u
#define TAG_UNSIGNED                2u
#define TAG_SIGNED                  3u
#define TAG_REAL                    4u
#define TAG_DOUBLE                  5u
#define TAG_OCTET_STRING            6u
#define TAG_CHARACTER_STRING        7u
#define TAG_BIT_STRING              8u
#define TAG_ENUMERATED              9u
#define TAG_DATE                    10u
#define TAG_TIME                    11u
#define TAG_OBJECT_ID               12u

#endif /* __BACNET_DEF_H */
